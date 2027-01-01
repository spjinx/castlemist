/// @file
/// @brief The format dispatcher: one MFT entry in, a previewable payload out.
/// @ingroup extract

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/native/gw2dat.h"

#include "castlemist/format/star_field.h"

namespace castlemist::extract {
struct PagedImage;  // castlemist/extract/pimg_paged.h
}

#include "castlemist/extract/content_types.h"
#include "castlemist/extract/collision_preview.h"
#include "castlemist/extract/map_types.h"
#include "castlemist/extract/media_types.h"
#include "castlemist/extract/model_types.h"

/// @addtogroup extract
/// @{

/// @brief What the Preview tab should show for a given entry.
enum class PreviewKind {
    None,      ///< Unrecognized binary -- hex view only.
    Image,     ///< ATEX family / DDS / PNG / JPEG / BMP / WebP.
    Model,     ///< MODL packfile; ExtractedEntry::model may be null without a struct template.
    Map,       ///< mapc/area packfile with placed props (prp2); classified only, read with world::load_world.
    Text,      ///< Printable text (html/css/js/xml/...) -> ExtractedEntry::text_preview.
    Strs,      ///< `strs` string table -> the string table view.
    Audio,     ///< ASND / ABNK / AMSP / raw audio -> ExtractedEntry::audio_clips.
    Content,   ///< cntc content datastore -> the interactive asset browser.
    Video,     ///< Bink cinematic (KB2*/BIK*), played straight out of `decompressed`.
    Cinematic, ///< CINP scene script -> the movies it drives plus its subtitles.
    StarField, ///< STAR packfile (a sky's `starFile`) -> the star map; ExtractedEntry::star_field.
};

/// @brief A sky's star field as the preview draws it (docs/research/gw2-sky.md §8).
struct StarFieldPreview {
    /// The stars as read; `field.error` says why a malformed file did not read.
    castlemist::format::StarField field;
    int atlas_width = 0;                ///< Pixels; 0 when the atlas was not decoded.
    int atlas_height = 0;
    std::vector<uint8_t> atlas_rgba;    ///< The atlas as RGBA8, top row first; empty: stars drawn as dots.
    /// How the atlas read: "256 x 256 DDS", or why it is missing ("not decodable", ...).
    std::string atlas_status;
};

/// @brief Everything the UI needs to display one .dat entry.
///
/// Both the raw and decompressed bytes are kept so the two hex tabs and both
/// export commands work without re-reading the archive; everything else is
/// derived from `decompressed`.
struct ExtractedEntry {
    /// @brief Raw on-disk bytes for this MFT entry, CRC32C still present ("before").
    std::vector<uint8_t> compressed;
    /// @brief Fully decompressed file bytes ("after") -- exactly what "Export Decompressed" writes.
    std::vector<uint8_t> decompressed;
    /// @brief Why the bytes cannot be trusted: a stored checksum does not match. Empty when all do.
    std::string damage;

    PreviewKind kind = PreviewKind::None; ///< Which surface the preview tab should show.
    bool is_image = false;                ///< `kind == PreviewKind::Image`; kept for existing call sites.

    /// @name Normalized preview image
    /// @brief Filled whenever @ref is_image, regardless of which decoder produced it.
    ///
    /// Callers do not need to know the source format:
    /// @code
    /// castlemist::gfx::set_texture(e.preview_dxgi_format, e.preview_width, e.preview_height,
    ///                     e.preview_pitch, e.preview_pixels.data(), e.preview_pixels.size());
    /// @endcode
    /// ATEX-family textures and PNG/JPEG/BMP/WebP are fully decoded to RGBA8888
    /// (`preview_dxgi_format == DXGI_FORMAT_R8G8B8A8_UNORM`); a passthrough
    /// "DDS " file keeps its native BCn blocks for the GPU to decode.
    /// @{
    uint32_t preview_dxgi_format = 0;  ///< DXGI format of @ref preview_pixels.
    uint32_t preview_width = 0;        ///< Pixels.
    uint32_t preview_height = 0;       ///< Pixels.
    uint32_t preview_pitch = 0;        ///< Row pitch in bytes (block pitch for BCn).
    std::vector<uint8_t> preview_pixels;    ///< The pixel data itself.
    std::string preview_format_label;  ///< Source format and decoder, e.g. "WebP (lossy)  [libwebp 1.6.0]".
    /// @brief A line the info panel adds to the image details, e.g. the solid pages a
    ///        PIMG atlas preview leaves out. Empty for most images.
    std::wstring preview_note;
    /// @brief The image is a composited PIMG atlas, so set_pimg_full_atlas() applies to it.
    bool is_pimg_atlas = false;
    /// @brief The extent such an atlas was drawn at: true = every page (pimg_full_atlas()
    ///        as the extraction read it). The setting can change while the extraction
    ///        runs, so whoever shows the result compares the two.
    bool pimg_full_extent = false;
    /// @brief Set for a PIMG atlas too large for one picture (a side over
    ///        extract::kPagedMinSide): its pages as a grid, each located in the archive,
    ///        for a viewer that loads them as needed (castlemist/extract/pimg_paged.h).
    ///        The preview pixels are then a small stand-in.
    std::shared_ptr<const castlemist::extract::PagedImage> pimg_paged;
    /// @brief With pimg_paged: the preview pixels hold no textured page (300 or more
    ///        of them: left to the viewer).
    bool pimg_pages_deferred = false;
    /// @brief A world map picture, or a page of one, whose alpha is the depth of the water:
    ///        the preview pixels are painted as the game shows them, solid, and
    ///        @ref stored_pixels holds the same picture as stored (RGBA8).
    ///        Known only once format::loaded_map_pictures() is there (@ref map_pictures_known).
    bool map_water = false;
    std::vector<uint8_t> stored_pixels;
    /// @brief Whether format::loaded_map_pictures() was there when this was drawn. If not, a
    ///        paged picture or a page of one is worth drawing again when it comes.
    bool map_pictures_known = false;
    /// @}

    /// @brief Filled for PreviewKind::Text and PreviewKind::Strs.
    std::wstring text_preview;

    /// @brief Filled for PreviewKind::Model; null if no struct template was loaded.
    std::shared_ptr<ModelPreview> model;

    /// @brief Set for a model's collision file (hvkC) that read: the file as parsed.
    ///        The entry is then a PreviewKind::Model whose @ref model draws the
    ///        collision (extract/collision_preview.h), so the model viewer shows it.
    std::shared_ptr<const castlemist::extract::CollisionDoc> collision;

    /// @brief Filled for PreviewKind::Audio: one entry per embedded sound.
    std::vector<AudioClipCPU> audio_clips;

    /// @brief Filled for PreviewKind::Content: every external asset fileId the blob references.
    std::vector<uint32_t> content_asset_ids;

    /// @brief Filled for PreviewKind::Video.
    ///
    /// The video data itself stays in @ref decompressed -- the player decodes it
    /// in place, so nothing is duplicated.
    VideoMeta video;

    /// @name Filled for PreviewKind::Cinematic (a CINP pack)
    /// @brief Everything the scene script ties together.
    ///
    /// The movie bytes are deliberately *not* loaded here; the UI pulls the
    /// selected one from the dat on demand, since each is tens of megabytes.
    /// @{
    std::vector<uint32_t>     cinp_video_ids;      ///< Referenced Bink movies, in sequence order.
    std::vector<int>          cinp_video_seq;      ///< CSCN sequence each movie belongs to (parallel array).
    std::vector<uint32_t>     cinp_other_ids;      ///< Other referenced assets (sound scripts, ...).
    int                       cinp_version = 0;    ///< CSCN chunk version.
    uint32_t                  cinp_sequences = 0;  ///< Scenes on the timeline.
    uint32_t                  cinp_text_resources = 0; ///< Dialogue slots (may hold no inline text).
    std::wstring              cinp_track_summary; ///< Track counts by group type.
    std::vector<SubtitleLine> subtitles;           ///< Timed dialogue from the CSCN timeline.
    /// @}

    /// @brief Filled for PreviewKind::Content: the objects that hold those assets.
    std::vector<ContentObject> content_objects;

    /// @brief Filled for PreviewKind::StarField.
    StarFieldPreview star_field;
};

/// @brief Extract and decompress one MFT entry.
///
/// Everything is first run through `castlemist::cmp::decompress_method0()` (the generic
/// ANet "method 0" stream), then the decompressed bytes are sniffed for a known
/// payload:
///
/// | Signature | Handled as |
/// |-----------|------------|
/// | `ATEX`/`ATTX`/`ATEC`/`ATEP`/`ATEU`/`ATET` | texture, via `gw2_atex.hpp` |
/// | `DDS ` | native BCn, decoded on the GPU |
/// | PNG / JPEG / BMP / RIFF-WebP / AVIF | still image, via the reference codecs |
/// | `strs` | string table |
/// | `PF` + `GEOM` | model (needs a struct template) |
/// | `PF` + `prp2` | map scene |
/// | `PF` `hvkC` + `havk` | a model's collision, drawn as a model |
/// | `PF` + `ASND`/`ABNK`/`AMSP`, raw `asnd` | audio |
/// | `PF` + `cntc` | content datastore |
/// | `PF` + `STAR` | a sky's star field |
/// | `PF` + `mpsd` | a map's baked sun shadow, as one depth picture |
/// | `KB2*`/`BIK*` | Bink video |
/// | anything printable | plain text |
///
/// @param data_gw2   An open archive. Only safe to call from the thread that owns it.
/// @param mft_index  Zero-based MFT index (the UI's row number).
/// @throws std::runtime_error, castlemist::cmp::decode_error on malformed data.
/// @see extract_entry(const std::string&, const MftData&) for background-thread use.
ExtractedEntry extract_entry(Gw2Dat& data_gw2, uint32_t mft_index);

/// @brief Background-thread-safe overload.
///
/// Takes a copy of the one MftData entry and the archive path, touching no
/// shared mutable state: it opens its own file handle and copies everything
/// else. The struct template, if any, is captured internally as a shared_ptr
/// snapshot.
///
/// @param file_path Path to the .dat.
/// @param entry     A copy of the MFT record to extract.
ExtractedEntry extract_entry(const std::string& file_path, const MftData& entry);

/// @brief Background-thread-safe overload that also enables DB-first type routing.
///
/// Identical to extract_entry(const std::string&, const MftData&) except it
/// additionally passes the entry's MFT index so the dispatcher can look up
/// its pre-computed type/container/chunks in the open gw2index DB
/// (base_id == mft_index + 1) and route straight to the correct
/// builder (model/map/content/strs/...) instead of re-sniffing the bytes.
/// Falls back to the same sniffing extract_entry() always does whenever no
/// index DB is open or it has no row for this id -- the result is identical
/// to the non-indexed overload in that case, just possibly slower to get
/// there. This is the overload the entry-list click handler uses.
///
/// @param file_path Path to the .dat.
/// @param entry     A copy of the MFT record to extract.
/// @param mft_index Zero-based MFT index (the UI's row number).
ExtractedEntry extract_entry_indexed(const std::string& file_path, const MftData& entry, uint32_t mft_index);

/// @brief extract_entry_indexed() that a newer request can stop.
///
/// Asks @p cancelled after reading the entry's bytes and returns nullopt, before the
/// decompress and the parse, when it says the result is no longer wanted (the user
/// has moved to another row). Otherwise the same result, and the same exceptions.
///
/// @param file_ids The entry's own fileIds (get_by_file_id on the caller's open
///                 archive), or null when the caller does not have them. With them a
///                 preview that only needs the ids (a map shadow's map) does not open
///                 the archive again to look them up.
std::optional<ExtractedEntry> extract_entry_indexed(const std::string& file_path, const MftData& entry,
                                                    uint32_t mft_index, const std::function<bool()>& cancelled,
                                                    const std::vector<uint32_t>* file_ids = nullptr);

/// @brief Identify and preview a file that is not inside a .dat.
///
/// Runs the same format detection as an archive entry, so anything the browser
/// can preview from Gw2.dat -- ATEX family, DDS, PNG/JPEG, Bink video, audio,
/// packfiles, text -- previews the same way off disk. That covers assets exported
/// from the archive as well as ones that were never in it.
///
/// Accepts both shapes this app can write: a finished file ("Export
/// Decompressed", or any ordinary .dds/.bik), and a raw MFT dump ("Export
/// Compressed") that still carries CRC32C framing and possibly Method0
/// compression. The two are indistinguishable by extension, so the reading is
/// chosen by trying the harmless one first and unwrapping only if that fails.
///
/// Never throws for unrecognised input -- it comes back as PreviewKind::None with
/// the bytes intact for the hex view.
///
/// @param bytes       The whole file.
/// @param source_path Where it came from; used to resolve model textures and shown in the UI.
ExtractedEntry extract_loose_file(std::vector<uint8_t> bytes, const std::string& source_path);

/// @name PIMG atlas preview extent
/// @brief How much of a PIMG paged-image atlas its preview shows.
///
/// false (default): the textured pages' rectangle; solid-colour pages outside it (a
/// filler border in 183 retail atlases) are left out and named in
/// ExtractedEntry::preview_note. true: every page, the border included, so the
/// textured part is drawn smaller. Kept for the session, not saved; takes effect on
/// the next extraction.
/// @{
void set_pimg_full_atlas(bool full);
bool pimg_full_atlas();
/// @}

/// @name Texture resolution preference
/// @brief Which member of a full/reduced texture pair model materials should load.
///
/// GW2 stores many textures as a pair at consecutive file ids (reduced at F,
/// full at F+1, same format, exactly double the dimensions) and a
/// material may reference *either*. Following the reference literally rendered
/// weapons and armour at half resolution.
///
/// Takes effect on the next model (re)load.
/// @{
void set_texture_full_res(bool full); ///< true (default) = prefer the full-res member.

/// @brief Decode the texture a fileId resolves to into CPU RGBA8888.
///
/// Exactly the entry the fileId names -- never the full/reduced sibling that
/// model materials switch to, whatever ::texture_full_res says. The character
/// ripper needs this: a piece's base texture and dye masks only line up (and
/// match its atlas math) as the Composite file names them; some have a
/// high-res sibling and some don't. Only safe
/// on the thread that owns @p dat. @return false for an unknown fileId or one
/// that isn't a decodable texture.
bool decode_texture_rgba(Gw2Dat& dat, uint32_t file_id, ModelTextureCPU& out);

/// @brief The full-resolution copy of a fileId's texture when GW2 ships one (a
///        same-format neighbour entry at exactly double size), else the entry
///        itself. `exact_width`, when given, receives the width of the entry
///        the fileId names, so the caller can tell the two apart.
bool decode_texture_full(Gw2Dat& dat, uint32_t file_id, ModelTextureCPU& out, int* exact_width = nullptr);

/// @brief The archive row (MFT index) to load for a fileId's texture: its
///        full-resolution copy when `full` and GW2 ships one, its reduced copy
///        when not `full`, else the fileId's own row. The pair is matched by
///        consecutive fileIds (reduced F, full F+1) as well as format and
///        double size -- never by archive order alone, which can put an
///        unrelated texture next door. SIZE_MAX for an unknown fileId.
///        Plain 32-bit "DDS " textures pair too: there the reduced file stores
///        a mip chain and the full one only its top level.
size_t texture_entry(Gw2Dat& dat, uint32_t file_id, bool full);

/// Classify a failed texture read. A valid archive entry that could not be read
/// or decoded has reason DecodeFailed.
castlemist::extract::MissingTextureReason missing_texture_reason(Gw2Dat& dat, uint32_t fileId);

/// @brief Decode a texture once for a capped cache.
///
/// Takes the reduced member of the full/reduced pair (independent of
/// set_texture_full_res), halves with a box filter while the longest side
/// exceeds `maxSize`, then builds box-filtered RGBA8 mips down to 4x4.
/// `out.fileId` is set even on failure; a failure leaves `out.mips` empty.
/// Returns false for `maxSize <= 0`. Never throws (safe on worker threads).
/// 2026-10-27: @p full takes the full-resolution member of a reduced / full pair (the VRChat world
/// export, whose maxSize bounds it anyway); false (the Map Window) keeps the reduced one.
bool decode_texture_capped(Gw2Dat& dat, uint32_t fileId, int maxSize, CappedTexture& out, bool full = false);
/// @brief The size and mips of @p out from RGBA8 pixels: halved until neither side passes @p maxSize.
///        False without a usable picture.
bool cap_texture(std::vector<uint8_t> px, int w, int h, int maxSize, CappedTexture& out);

/// @brief The model at `file_id`, built against the already-open `dat` --
///        unlike extract_entry(), which reopens (re-parses) the whole dat for
///        every model it builds. nullptr if it isn't a model or fails to load.
///        `want_game` = false skips the game (bgfx) shaders, as a map load does:
///        tracing them costs an AMAT walk per material.
std::shared_ptr<ModelPreview> load_model_by_fileid(Gw2Dat& dat, uint32_t file_id, bool want_game = true);

/// @brief The bgfx state word of a material file's colour effect (the one the game shaders'
///        trace picks), read once per (file, material token). Thread-safe; one per map load.
class MaterialBlendWords {
public:
    struct Word {
        std::optional<uint64_t> state;   ///< empty when the file does not resolve or has no colour effect
        bool modelColor = false;         ///< the effect's shaders read ModelColor
        bool modelColorAll = false;      ///< ... and it colours the whole texture (placement_colours_all)
        std::shared_ptr<const castlemist::extract::ColorLayerRules> layers;   ///< its colour layers; never null once read
        bool neverCut = false;           ///< its shaders never discard by a texture (ModelMaterialCPU::neverCut)
        uint8_t plant = 0;               ///< ModelMaterialCPU::plant
    };
    Word get(Gw2Dat& dat, uint32_t amatFile, uint64_t materialToken);

private:
    std::mutex mutex_;
    std::map<std::pair<uint32_t, uint64_t>, Word> words_;
};

/// @brief How a model is loaded.
struct ModelLoadOptions {
    bool wantGame = true;       ///< Also trace the game (bgfx) shaders per material.
    /// @brief false = header-only textures: fileId/baseId/size/format/mips/isNormal
    ///        filled, `rgba` empty, decoded later by the caller (a capped cache).
    ///        With false, ModelTextureCPU::channels and hasCutout stay at their
    ///        defaults (they are measured from pixels) and `rgba` stays empty.
    ///        mipCount is exact for single-mip entries and otherwise the full chain
    ///        count for the size (the mip table is not read).
    bool decodeTextures = true;
    /// @brief false = the file's own clips only: its animation imports are listed
    ///        (ModelPreview::animationImports) and not opened. The animation viewer
    ///        loads a host this way and fetches single clips (anim_view.h); a
    ///        skeleton file with 70 imports otherwise costs seconds to open.
    bool resolveAnimImports = true;
    /// @brief true = also the file's own blend shapes (ModelMeshCPU::morphs, weight 0): the model
    ///        view and the single-model exports. Off for maps, worlds and the character
    ///        ripper, whose meshes carry keys of their own.
    bool blendShapes = false;
    /// @brief true = also ModelMeshCPU::fileShapes, so that the clips move the shapes: the model view.
    bool clipShapes = false;
    /// @brief true = the model's cloth is among its meshes, in the shape it rests in
    ///        (extract/cloth_mesh.h): the model view and whatever shows or exports one model. Off for
    ///        maps and worlds, which add it themselves (exportgltf::append_cloth_meshes), and for the
    ///        character ripper. ModelPreview::clothPieces has the pieces either way.
    bool clothMeshes = false;
    /// @brief true = a rig with eyes gets ModelPreview::aimSettings: for a model that is looked at.
    bool aimSettings = false;
    /// @brief Fill ModelMaterialCPU::colorLayers through this cache, and with wantGame false also blendWord,
    ///        modelColor and neverCut.
    MaterialBlendWords* blendWords = nullptr;
    /// @brief The named set of materials to take (MODL permutations[], token64); 0, or a name
    ///        the model does not have: its first set.
    uint64_t permutation = 0;
    /// @brief true = read this model's textures and animation files on several threads: for one
    ///        file opened by itself. Off for loaders that already run many models at once.
    bool parallel = false;
    /// @brief false = no see-through surfaces (extract/see_through.h): for a load whose pictures
    ///        nobody looks at (a skeleton, its particles). They cost up to seconds. Needs wantGame
    ///        and decodeTextures.
    bool bakeSurfaces = true;
    /// @brief Asked while the surfaces are baked, from several threads: true = the model is not wanted any more.
    std::function<bool()> stop;
    /// @brief true = the reduced member of every full/reduced texture pair, whatever set_texture_full_res() says:
    ///        for a load that only measures its textures.
    bool reducedTextures = false;
};

/// @brief As the bool overload, with explicit options.
std::shared_ptr<ModelPreview> load_model_by_fileid(Gw2Dat& dat, uint32_t file_id, const ModelLoadOptions& opts);

/// @brief A terrain chunk material's game shaders, traced like a MODL material's
///        (the AMAT's default colour effect, no material token): the Map
///        window's In-game shading draws terrain with them
///        (docs/research/map-game-look-plan.md, gw2-world-materials.md §2).
///
/// Terrain binds its textures by `texIndexArray` position (§1.1), so the trace
/// is positional: every material sampler's `gameTex` is the position
/// (0 .. @p positions - 1) whose texture it samples, for the caller to resolve
/// per chunk; an engine-global slot keeps `gameTex` -1 and its `global` role,
/// as does a sampler past @p positions. No constants (a terrain material has
/// none: `constArray` is empty on the test maps). Null when the AMAT does not
/// load or has no usable colour effect. Thread-safe like load_model_by_fileid.
std::shared_ptr<const GameMaterial> trace_terrain_game_material(Gw2Dat& dat, uint32_t amatFileId, size_t positions);

/// @brief An env water preset's game shaders (PackMapEnvDataWater
///        `materialFilename`, e.g. AMAT 187551), traced positionally like
///        trace_terrain_game_material: a material sampler's `gameTex` is the
///        position in the preset's `textureFilenames` (0 .. @p positions - 1);
///        the engine targets (reflection role 46, scene depth 35, scene colour
///        36, env cube 33, shadow map 37) keep `gameTex` -1, their stand-in
///        `global` and their `engineRole`.
///
/// The preset's constants (@p constantTokens with @p constantValues, as stored)
/// bind by uniform name, then by the picked shaders' own constant tokens (the
/// shore and specular constants `spclr`, `shrclr`, `wtrshr`, ... pair with
/// `SpecularCp`, `ShoreColor`, `ShoreDepth`, ... only that way). The
/// `wtrprm*` / `wtrclr*` constants are stored zero and filled by the client
/// per frame; the renderer writes them. Null when the AMAT does not load or has
/// no usable colour effect. Thread-safe like load_model_by_fileid.
std::shared_ptr<const GameMaterial> trace_water_game_material(Gw2Dat& dat, uint32_t amatFileId, size_t positions,
                                                              const std::vector<uint32_t>& constantTokens,
                                                              const std::vector<std::array<float, 4>>& constantValues);
bool texture_full_res();              ///< Current preference.
/// @}

/// @brief Find the cinematic script that drives a Bink movie and pull its subtitles.
///
/// GW2's pre-rendered movies are played by a CINP cinematic (chunk `CSCN`): the
/// CINP references the `.bik` by fileId, carries the dialogue as TextResource
/// entries, and fires them from a track of trigger keys that each hold a time
/// and the text's token. So a subtitle is
/// `(trigger.time, textResource[trigger.token1])`.
///
/// @param dat_path      Path to the .dat.
/// @param cinp_base_ids CINP packs to search, from the index DB.
/// @param video_file_id The movie to match.
/// @param out           Receives the subtitles, sorted by time.
/// @return The CINP baseId that matched, or 0.
///
/// @warning Reads and decompresses every candidate: ~1400 CINP packs take a
///          couple of seconds. Call it off the UI thread or behind a wait cursor.
uint32_t find_video_subtitles(const std::string& dat_path,
                              const std::vector<uint32_t>& cinp_base_ids,
                              uint32_t video_file_id, std::vector<SubtitleLine>& out);

/// @brief Read one Bink movie out of the dat by fileId.
/// @param error Receives the read or decode error, if requested.
/// @return The bytes `castlemist::vid::open` wants; empty on failure or if the entry is not a Bink.
std::vector<uint8_t> load_video_by_fileid(const std::string& dat_path, uint32_t file_id,
                                         std::string* error = nullptr);

/// @}
