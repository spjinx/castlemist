/// @file
/// @brief Internal seam of the extract layer -- helpers shared between its .cpp files.
///
/// @warning Not a public header. Nothing outside `src/extract/` may include it:
///          these declarations follow the .dat's quirks and change whenever a new
///          format is reverse-engineered. The layer's public API is
///          `castlemist/extract/entry_extractor.h`.
///
/// The extract layer used to be one 2500-line translation unit whose helpers all
/// lived in an anonymous namespace. Splitting it by *format family* -- one file
/// per thing the .dat can contain -- meant giving those helpers a real namespace;
/// this header is that namespace's declaration.

#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "castlemist/format/strs_keys.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model_types.hpp"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/pimg_paged.h"

namespace castlemist::extract {

// ---------------------------------------------------------------- threading --

/// @brief Run `fn(0..n-1)` across a small worker pool.
///
/// A dynamic index queue rather than a static split, so uneven work (map props
/// range from a 200-triangle rock to a 40 000-triangle building) balances
/// itself. Falls back to a serial loop for `n <= 1` or a single-core machine.
template <class F>
void parallel_for(size_t n, F&& fn) {
    if (n == 0) return;
    unsigned hw = std::max(1u, std::thread::hardware_concurrency());
    unsigned nt = static_cast<unsigned>(std::min<size_t>(hw, n));
    if (nt <= 1) {
        for (size_t i = 0; i < n; ++i) fn(i);
        return;
    }
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    pool.reserve(nt);
    auto work = [&] {
        for (size_t i = next.fetch_add(1); i < n; i = next.fetch_add(1)) fn(i);
    };
    // Windows may refuse a thread when it is short of memory: go on with those that started.
    for (unsigned t = 0; t < nt; ++t) {
        try { pool.emplace_back(work); } catch (const std::system_error&) { break; }
    }
    if (pool.empty()) work();
    for (auto& th : pool) th.join();
}

// ------------------------------------------------------- signature sniffing --
// image_preview.cpp

/// @brief True when @p data starts with the four bytes of @p magic.
bool starts_with_magic(const std::vector<uint8_t>& data, const char (&magic)[5]);

/// @brief True for any ATEX-family container `castlemist::atex::parse` understands.
///
/// Covers ATEX/ATTX/ATEC/ATEP/ATEU/ATET and their `C`-prefixed twins
/// (CTEX/CTTX/...), which are the same format under a different magic.
bool is_atex_family(const std::vector<uint8_t>& data);

bool is_png(const std::vector<uint8_t>& data);  ///< PNG signature check.
bool is_jpeg(const std::vector<uint8_t>& data); ///< JPEG SOI check.
bool is_bmp(const std::vector<uint8_t>& data);  ///< Windows BMP `BM` check.

/// @brief Unchecked little-endian 32-bit read (callers have already bounds-checked).
uint32_t read_u32_le(const std::vector<uint8_t>& data, size_t offset);

/// @brief Short human name for a DXGI format, e.g. `DXGI_FORMAT_BC3_UNORM` -> "BC3".
const char* dxgi_short_name(uint32_t format);

/// @brief True when a texture format label names a two-channel normal map.
bool is_normal_format(const std::string& fmt);

/// @brief Heuristic: a greyscale texture with large near-black areas is a glow/alpha mask.
///
/// Ported from `gw2viewer.cpp::looks_like_effect`. Samples every 97th pixel.
bool looks_like_effect(const std::vector<uint8_t>& rgba);

/// @brief Decode a standalone "DDS " file into the preview fields, keeping native BCn.
/// @return false when the DDS is not a recognized BC format.
bool fill_preview_from_dds(ExtractedEntry& result);

/// @brief Decode an ATEX-family container to RGBA8888 via `gw2_atex.hpp`.
/// @return false on any parse or decode failure, so the entry falls back to hex.
bool fill_preview_from_atex(ExtractedEntry& result);

/// @brief The preview's RGBA8 pixels as the game paints them where their alpha is water
///        depth (format/map_pictures.h); the stored ones go to ExtractedEntry::stored_pixels.
void paint_preview_water(ExtractedEntry& result);

// --------------------------------------------------------- texture sourcing --
// texture_source.cpp

/// @brief Decompress one MFT entry addressed by physical index (== baseId - 1).
std::vector<uint8_t> decompress_by_index(Gw2Dat& dat, uint32_t index);

/// @brief Decompress the entry a fileId resolves to and decode its ATEX to RGBA.
///
/// Honours ::texture_full_res: a material may reference either member of a
/// full/reduced texture pair, so the resolved index is adjusted to the wanted
/// one before decoding.
///
/// @return false when the fileId is unknown or is not a decodable texture.
bool decode_texture_by_fileid(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out);

/// @brief As decode_texture_by_fileid, with the full/reduced choice made explicit
///        instead of read from ::texture_full_res.
bool decode_texture_by_fileid_res(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out, bool want_full);

/// @brief The entry the fileId names, never its full/reduced sibling.
bool decode_texture_exact(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out);

/// @brief The full-resolution sibling when one exists; `exact_width` gets the named entry's width.
bool decode_texture_full_res(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out, int* exact_width);

// -------------------------------------------------------------- game shaders --
// game_shader.cpp

/// @brief Parse a bgfx shader blob (v11) into raw DXBC plus its uniform table.
///
/// Byte-for-byte the layout `gw2gsviewer.cpp::parse_bgfx` reads: a `V`/`F`/`C`
/// stage tag and version, hashes, then the uniform records and the bytecode.
///
/// @param blob      The bgfx blob.
/// @param dxbc      Receives the shader bytecode.
/// @param uniforms  Receives the uniform table.
/// @param constBuf  Receives the constant-buffer size marker.
void parse_bgfx(const std::vector<uint8_t>& blob, std::vector<uint8_t>& dxbc,
                std::vector<GameShaderUniform>& uniforms, uint32_t& constBuf);

/// @brief Append to @p out a cbuffer write for each of @p constants that names
///        one of @p uniforms.
///
/// By name: a constant's token32 decodes to its uniform's name, compared
/// through constant_of_uniform (so `prjfall` takes the constant that decodes as
/// `prkfall`). Samplers and engine-filled uniforms are
/// skipped; a constant binds to the first uniform that matches. @p matIndex only
/// labels the `GW2_CONSTDBG` trace.
void bind_material_constants(const std::vector<castlemist::model::MatConstant>& constants,
                             const std::vector<GameShaderUniform>& uniforms, uint32_t matIndex,
                             std::vector<GameConstOverride>& out);

/// @brief Append to @p out a cbuffer write for each of @p constants that
///        bind_material_constants left unbound (no write at its uniform's
///        offset in @p out yet) and whose token is one of the shader's own
///        constant tokens.
///
/// An AMAT shader lists one token per bgfx uniform, in the uniform table's
/// order with the samplers left out (AmatShader::constantTokens): AMAT 187551
/// VS 0 has 16 uniforms and 16 tokens, PS 3 18 and 18, and its `spclr`,
/// `shrclr`, `wtrshr` ... sit where `SpecularCp`, `ShoreColor`, `ShoreDepth`
/// ... sit. A constant whose token is @p tokens[i] binds to the i-th
/// non-sampler uniform. Nothing binds when the two counts differ, and an
/// engine-filled uniform (is_engine_uniform) is never written.
void bind_constants_by_shader_tokens(const std::vector<castlemist::model::MatConstant>& constants,
                                     const std::vector<GameShaderUniform>& uniforms,
                                     const std::vector<uint32_t>& tokens, std::vector<GameConstOverride>& out);

/// @brief Trace a material to its AMAT package and extract the game's own VS+PS.
///
/// The AMAT sits at `baseId - 1` of the material's `materialFile` texture. This
/// picks a vertex/pixel pair, parses both with ::parse_bgfx, resolves the
/// sampler bindings against the model's textures, and pulls the material
/// constant defaults.
///
/// @param dat        Open archive.
/// @param tpl        Struct template (`gw2_packfile.json`).
/// @param m          The material to resolve.
/// @param get_tex    Callback mapping a texture fileId to a ModelPreview::textures index.
/// @param effectHint True when the material was classified as an effect.
/// @param blended    Draw with the AMAT's blended colour effect when it has one
///                   (the material editor's choice), not its default effect.
/// @return A GameMaterial whose `ok` is false when no usable shaders were found.
GameMaterial extract_game_material(Gw2Dat& dat, const nlohmann::json& tpl,
                                   const castlemist::model::Material& m,
                                   const std::function<int(uint32_t)>& get_tex, bool effectHint,
                                   bool blended = false);

// ------------------------------------------------------------ model preview --
// model_preview.cpp

/// @brief Read the MODL bytes a fileId points at (generic decompress, no parsing).
std::vector<uint8_t> load_modl_bytes_by_fileid(Gw2Dat& dat, uint32_t fileId);

/// @brief Build a renderable model from MODL bytes, using an already-open archive.
///
/// @param modl_bytes Decompressed MODL packfile.
/// @param dat        Open archive, for the material textures.
/// @param tpl        Struct template.
/// @param want_game  Also extract the game's bgfx shaders (single-model path only:
///                   it costs an extra AMAT trace per material, which would make
///                   map loads crawl).
/// @return null when the file carries no usable geometry.
std::shared_ptr<ModelPreview> build_model_preview(const std::vector<uint8_t>& modl_bytes, Gw2Dat& dat,
                                                  const nlohmann::json& tpl, bool want_game = false);

/// @brief As above, with full load options (decodeTextures=false keeps textures header-only).
std::shared_ptr<ModelPreview> build_model_preview(const std::vector<uint8_t>& modl_bytes, Gw2Dat& dat,
                                                  const nlohmann::json& tpl, const ModelLoadOptions& opts);

/// @brief The file's own blend shapes of one mesh, by name, at weight 0. One that moves no
///        vertex is left out; a second one of the same name gets a number.
std::vector<MorphTargetCPU> game_blend_shapes(const castlemist::model::Mesh& mesh);

/// @brief An animation entry's model (a MODL without geometry) for the single-entry
///        preview: the game shaders traced as for any entry, and its imported banks
///        opened unless animation_entries_light() (anim_view.h) is on.
std::shared_ptr<ModelPreview> build_anim_entry_preview(const std::vector<uint8_t>& modl_bytes, const std::string& dat_path,
                                                       const nlohmann::json& tpl);

/// @brief Record `clips` on `out`: animationTokens gets every clip; animClips,
///        animClipBank and animClipTokens get the ones `decode` returns valid;
///        animClipErrors gets the ones it returns granny::Status::Malformed.
void append_decoded_clips(const std::vector<castlemist::model::AnimClip>& clips, ModelPreview& out,
                          const std::function<castlemist::granny::Anim(const castlemist::model::AnimClip&)>& decode);

/// @brief The production form: each clip decoded by granny::decodeClip (its blob at
///        its own AnimClip::ptrSize, granny_clips.hpp), the decode "Game 1:1" uses too.
void append_decoded_clips(const std::vector<castlemist::model::AnimClip>& clips, ModelPreview& out);

/// @brief What the first bytes of an (uncompressed) ATEX say.
struct AtexHeader {
    int width = 0, height = 0;
    std::string fmt;            ///< Format label, as ModelTextureCPU::fmt.
    uint32_t firstMipSize = 0;  ///< dataSize of mip 0 (0 when the prefix is too short for it).
};
/// @brief Parse width/height/format (+ mip 0 size) from at least 12 bytes. False on bad magic/fourCC.
bool parse_atex_header(const uint8_t* data, size_t n, AtexHeader& out);
/// @brief Mip count for an ATEX of `totalSize` decompressed bytes, from its header alone:
///        1 when mip 0 fills the file, else the full chain down to 1x1.
int estimate_mip_count(const AtexHeader& h, size_t totalSize);

/// @brief 2x2 box-average halving of RGBA8 (rounded); ow = max(1, w/2), oh = max(1, h/2); odd edges clamp.
void halve_rgba(const std::vector<uint8_t>& in, int w, int h, std::vector<uint8_t>& out, int& ow, int& oh);

/// @brief Mip chain from `level0` (RGBA8), halving until both sides are <= 4. Level 0 is first.
std::vector<std::vector<uint8_t>> build_mips(std::vector<uint8_t> level0, int w, int h);

/// @brief decode_texture_capped's fallback for an entry that is a plain "DDS "
///        file, not ATEX (ruling P9; e.g. the water bump 186359): the top mip
///        through dds::decode_rgba8 (uncompressed 32-bit only), `baseId` =
///        @p i0 + 1, `fmt` "DDS", not a normal map. False (never throws) for
///        any other magic, a block-compressed or other format, or short pixels.
bool decode_dds_bytes(const std::vector<uint8_t>& bytes, size_t i0, ModelTextureCPU& out);

/// @brief The raw bytes of @p fileId when it is a plain "DDS " cubemap (DDSCAPS2_CUBEMAP);
///        false (never throws) for anything else.
bool read_dds_cube_by_fileid(Gw2Dat& dat, uint32_t fileId, std::vector<uint8_t>& bytes);

/// @brief read_dds_cube_by_fileid() for GameSamplerCPU::cube; null when the file is no cubemap.
std::shared_ptr<const std::vector<uint8_t>> read_material_cube(Gw2Dat& dat, uint32_t fileId);

/// @brief Size of the plain "DDS " entry in archive row @p row, from its header; false if it is none.
bool dds_row_size(Gw2Dat& dat, size_t row, int& w, int& h);

/// @brief Header-only texture: fileId, baseId, size, fmt, mipCount, isNormal; `rgba` left empty.
bool peek_texture_by_fileid(Gw2Dat& dat, uint32_t fileId, ModelTextureCPU& out);

/// @brief Overload that opens its own archive handle, for background threads with no shared Gw2Dat.
///        @p materials: the named set of materials to take (ModelLoadOptions::permutation).
std::shared_ptr<ModelPreview> build_model_preview(const std::vector<uint8_t>& modl_bytes,
                                                  const std::string& dat_path,
                                                  const nlohmann::json& tpl, bool want_game = false,
                                                  const std::function<bool()>& stop = {}, uint64_t materials = 0);

/// @brief Text fallback for a MODL build_model_preview() turned down (no mesh
/// AND no skeleton anywhere in the file). Empty when there is nothing to
/// describe either (not even an animation clip).
std::wstring describe_animation_only_modl(const std::vector<uint8_t>& modl_bytes, const nlohmann::json& tpl);

/// @brief One texture slot of a MODL material, as the material lists it.
struct MaterialTextureSlot {
    uint32_t fileId = 0;
    std::string role;  ///< the slot's token up to its first '_' ("glow", "mask", ...; may be empty)
    uint8_t uv = 0;
    uint8_t uvAnim = 0;  ///< MatTexture::uvAnimId
};

/// @brief Roles that are layers over the base colour: mask, decal, detail, glow*.
bool is_layer_role(const std::string& role);

/// @brief The files a material names only under layer roles -- never its base
///        colour or normal (character armor leaves the diffuse slot empty and
///        keeps only such layers). A file that also has a non-layer slot (AMAT
///        511663: one file is the diffuse AND the glow) is not one of them.
std::set<uint32_t> layer_only_files(const std::vector<MaterialTextureSlot>& slots);

/// @brief Sets diffuseUv / normalUv and fills extraTextures from the slots,
///        keyed by slot, not by file: the first non-layer slot of the diffuse
///        (normal) file claims it; a later slot of that file merges only when
///        its role is the claiming one; every other slot is an ExtraTexture.
///        A diffuse in @p layerOnly is dropped (diffuseTex = -1).
/// @param texIndexOf fileId -> index into ModelPreview::textures, or -1.
void assign_texture_slots(ModelMaterialCPU& mat, const std::vector<MaterialTextureSlot>& slots,
                          const std::set<uint32_t>& layerOnly,
                          const std::function<int(uint32_t)>& texIndexOf);

/// @brief Fills ModelMaterialCPU::colorLayers: @p rules with the textures and constants of @p m.
///        Leaves it empty when a texture is missing or the bottom layer is not the diffuse.
void fill_color_layers(ModelMaterialCPU& mat, const castlemist::model::Material& m, const ColorLayerRules& rules,
                       const std::function<int(uint32_t)>& texIndexOf);

// -------------------------------------------------------------- PIMG atlases --
// pimg_atlas.cpp

/// @brief A paged-image atlas: a grid of tiles, each an external texture.
///
/// A PIMG packfile (chunk `PGTB`) holds no pixels of its own. Each page names a
/// texture by fileId, or (fileId 0) carries one solid colour, at a `(cx, cy)` grid
/// coordinate; the preview is the composite.
struct PimgAtlas {
    int tileW = 0;        ///< Tile width in pixels.
    int tileH = 0;        ///< Tile height in pixels.
    uint32_t format = 0;  ///< Tile fourcc, e.g. `'DXT5'`.
    int minX = 0, minY = 0, maxX = 0, maxY = 0; ///< Grid extent: every page's, solid ones included (the full atlas).
    /// @brief The textured pages' rectangle, the default preview's extent; every page's
    ///        when none is textured. Only solid pages lie outside it.
    int cropMinX = 0, cropMinY = 0, cropMaxX = 0, cropMaxY = 0;
    /// @brief One tile.
    struct Page {
        int cx;            ///< Grid column.
        int cy;            ///< Grid row.
        uint32_t fileId;   ///< The tile texture; 0 for a solid-colour page.
        uint8_t rgba[4];   ///< A solid-colour page's colour (stored BGRA, kept as RGBA); 0 otherwise.
        int layer = 0;     ///< Index into layers (PagedImagePageDataV3::layer).
        uint32_t flags = 0; ///< PagedImagePageDataV3::flags.
    };
    std::vector<Page> pages; ///< Every tile in the atlas.
    /// @brief One entry of the table's layers[] (PagedImageLayerDataV3).
    struct Layer {
        int rawW = 0, rawH = 0;    ///< rawDims
        int tileW = 0, tileH = 0;  ///< strippedDims: a page's size in pixels
        uint32_t rawFormat = 0, format = 0, diskFormat = 0;  ///< fourccs; `format` is strippedFormat
    };
    std::vector<Layer> layers;   ///< As stored; tileW/tileH/format above are layers[0]'s.
    uint32_t rawPageCount = 0;   ///< Entries of the table's rawPages array (not read further).

    /// @brief How many pictures the preview shows side by side: one for each layer.
    ///
    /// Every two-layer PIMG of the game is a terrain control image, not a picture: layer
    /// 0's four channels are blend weights (alpha is the fourth), layer 1's are colour
    /// changes. Drawn over each other, layer 1 hides layer 0 and the fourth weight fades
    /// the other three. So the layers are drawn apart, and their channels as stored.
    int shownLayers() const { return layers.empty() ? 1 : (int)layers.size(); }
    bool isData() const { return layers.size() > 1; }
    /// The picture @p pg is drawn in: its layer, 0 for an index the file does not have.
    int shownLayer(const Page& pg) const { return pg.layer > 0 && pg.layer < shownLayers() ? pg.layer : 0; }
    /// "DXT5", or "DXT5 + DXT1, layers side by side" (a character below space is '?').
    std::string formatLabel() const;
};

/// @brief Parse a PIMG packfile's `PGTB` chunk into a PimgAtlas.
/// @return false when @p blob is not a PIMG.
bool parse_pimg(const std::vector<uint8_t>& blob, PimgAtlas& out);

/// @brief How many solid pages of one colour lie outside the atlas's crop.
struct PimgOuterSolid {
    uint8_t rgba[4];  ///< The colour, as PimgAtlas::Page::rgba.
    size_t count;     ///< Pages of that colour outside the crop.
};

/// @brief The solid pages outside the textured pages' rectangle (PimgAtlas::cropMinX..),
///        counted by colour, the most common first (ties in colour order).
std::vector<PimgOuterSolid> pimg_outer_solid_pages(const PimgAtlas& atlas);

/// @brief "312 outer solid pages not shown (opaque black ×300, clear ×12)": what the
///        default preview leaves out, or with @p shown that the full atlas draws them.
///        Empty when no page lies outside the crop.
std::wstring describe_outer_solid_pages(const std::vector<PimgOuterSolid>& outer, bool shown);

/// @brief Decode the atlas's tiles and blit them into one preview image.
///
/// The canvas is the textured pages' rectangle (PimgAtlas::cropMinX..) by default, so
/// the solid border some atlases carry does not shrink the picture; with
/// @p full_atlas it is every page's (PimgAtlas::minX..). Either way the solid pages
/// outside the crop are reported in ExtractedEntry::preview_note.
///
/// Downscales to fit a 2048-pixel bound and decodes at most a few hundred textured
/// tiles (subsampling beyond), so a 67x104-tile world map still previews in seconds.
/// Solid-colour pages inside the canvas are all painted, first, under the textured ones.
/// An atlas with several layers draws them side by side, layer 0 first, each channel as
/// stored (PimgAtlas::isData). With @p water its alpha is the depth of water: the preview
/// is painted as the game does it (paint_preview_water).
///
/// @return A human-readable format label, or an empty string on failure.
std::string composite_pimg(const PimgAtlas& atlas, Gw2Dat& dat, ExtractedEntry& result, bool full_atlas = false,
                           bool water = false);

/// @brief The atlas as a grid of pages (castlemist/extract/pimg_paged.h): the full
///        extent with @p full_atlas, else the crop.
PagedImage paged_image_of(const PimgAtlas& atlas, bool full_atlas);

// -------------------------------------------------------------- audio banks --
// audio_bank.cpp

/// @brief Collect the ASND fileIds an AMSP sound script references.
///
/// AMSP holds no samples: its `metaSound` array names external ASND entries. Chunk
/// v33 with 64-bit pointers is read without a template; any other version only
/// through @p tpl (Extractor::parseSoundScript). With no template for such a file, or
/// one that cannot read it, the result is empty and @p why says so.
std::vector<uint32_t> parse_amsp_sound_ids(const std::vector<uint8_t>& blob, const nlohmann::json* tpl = nullptr,
                                           std::string* why = nullptr);

/// @brief Load every sound an AMSP script references into `result.audio_clips`, with
///        the struct template if one is loaded (tpl::get_or_auto_load()).
/// @return false when the script references nothing loadable; @p why then says why
///         when that is not the script's own content (parse_amsp_sound_ids()).
bool build_amsp_audio(const std::vector<uint8_t>& amsp, const std::string& dat_path,
                      ExtractedEntry& result, std::string* why = nullptr);

/// @brief List an ABNK bank's voice slots in `result.audio_clips`, walked by struct.
///
/// Every filled slot becomes a clip carrying its voiceId: a whole audio file keeps its
/// bytes (playable with an empty `status`, or "export only: ..." for WAV / FLAC), the
/// others have empty data and a `status` (castlemist::audio::bankEntryStatus: "likely
/// encrypted", "unsupported: ...", "unreadable: ..."; the same words gw2dat_cli
/// voice-export uses). Each voiceId is linked to its txtv
/// textId when an index is open, and to the spoken line when the textbase is loaded
/// (see voice_text_id). The archive is loaded at most once per call.
/// @return false when the struct walk cannot read the bank's slot table (the caller
///         falls back to the MP3 frame scan, which castlemist::audio::extract logs), or
///         every slot is empty.
bool build_bank_audio(const std::vector<uint8_t>& abnk, const std::string& dat_path,
                      ExtractedEntry& result);

/// @brief The textId whose spoken line is @p voiceId, from the dat's txtv (TextPackVoices).
///
/// txtv is one-to-one (256,169 textIds, as many distinct voiceIds, 2026-12-16 dat), so the
/// reverse map is exact. The map is cached with what it was built from: the dat file
/// (path, size, write time), the index connection (castlemist::db::connection_state:
/// bound revision, index revision and generation id, and a token that is new at every
/// open) and the file behind it (castlemist::db::change_token: still that generation, and
/// no commit by another connection since). A change to any of them rebuilds it, so closing
/// the index unlinks the voices, a repaired index reopened at the same path is read again
/// (review R46b M4), so is a working index rewritten in place while open (review R46c M4),
/// and so is a patched dat. The build queries only that connection, and a build that is not the whole
/// answer (a read failed, a txtv does not parse, the index names a baseId the dat lacks,
/// or the state moved while it ran) is used once and not cached. 0 when no usable index is
/// open, the dat has no txtv, or the voiceId is not in it.
uint32_t voice_text_id(const std::string& dat_path, uint32_t voiceId);
/// @brief voice_text_id, loading the archive through @p get_dat when the map has to be built
/// (null: dat_path could not be loaded). For tests: the archive load is the point between
/// reading the index's txtv list and publishing the map.
uint32_t voice_text_id(const std::string& dat_path, uint32_t voiceId, const std::function<Gw2Dat*()>& get_dat);

/// @brief The most txtv entries a voice map reads. The 2026-12-16 dat has one; an index that
/// lists more gets a map of the first ones that is used once and not cached (review R46c M4).
inline constexpr int kVoiceMapMaxTxtv = 16;

/// @brief Whether a voice map built from dat_path's current state is cached (for tests:
/// a build that was not the whole answer must not be).
bool voice_text_map_published(const std::string& dat_path);

// ------------------------------------------------------------ content store --
// content_store.cpp

/// @brief Human-readable summary of a cntc `PackContent` header.
std::wstring parse_cntc_summary(const std::vector<uint8_t>& blob);

/// @brief The fileRefs table a cntc's file slots index: its own, else the archive's root pack's.
/// Empty, never null, when neither is there. The root pack's is read once per archive file.
std::shared_ptr<const std::vector<uint32_t>> cntc_shared_file_refs(const std::vector<uint8_t>& pack,
                                                                   const std::string& dat_path);

/// @brief Every external asset fileId a cntc references through @p file_refs, deduped.
/// @param cap Stop after this many, so a 8.5 MB content blob cannot stall the UI.
std::vector<uint32_t> cntc_referenced_asset_ids(const std::vector<uint8_t>& blob, size_t cap,
                                                const std::vector<uint32_t>& file_refs);

/// @brief Parse a cntc into its content objects (type, id, assets through @p file_refs, strings).
std::vector<ContentObject> parse_cntc_objects(const std::vector<uint8_t>& blob, size_t cap,
                                              const std::vector<uint32_t>& file_refs);

/// @brief Peek an entry by fileId and name what it is ("texture", "model", "audio", ...).
std::string classify_fileid(Gw2Dat& dat, uint32_t fileId);

// ---------------------------------------------------------- packfile summaries --
// pf_summary.cpp

std::wstring parse_eula_summary(const std::vector<uint8_t>& blob);  ///< `eula` PackEulaV0.
std::wstring parse_composite_summary(const std::vector<uint8_t>& blob);  ///< `cmpc` PackCompositeV20.
std::wstring parse_abix_summary(const std::vector<uint8_t>& blob);  ///< `ABIX`/`BIDX` bank index.

/// @brief `txtm` / `txtv` / `txtV` text-pack manifests.
/// @param dat_path Needed to resolve referenced string entries inline.
std::wstring parse_textpack_summary(const std::vector<uint8_t>& blob, const std::string& dat_path);

/// @brief A global textId's (English) string via the loaded textbase and RC4 keys; empty when unresolvable.
/// @param cache strs bytes by fileId, shared across the lookups of one caller.
///
/// The file, its base and the decoded text all come from @p tables, one snapshot of the
/// string-key tables (review R46b M6: separate lookups during a reload could take the file
/// from one load and the base from another, and return nothing or another record's text).
/// Without @p tables, one snapshot is taken for this call.
std::wstring resolve_textid_string(Gw2Dat& dat, uint32_t textId,
                                   std::unordered_map<uint32_t, std::vector<uint8_t>>& cache);
std::wstring resolve_textid_string(const castlemist::skeys::Snapshot& tables, Gw2Dat& dat, uint32_t textId,
                                   std::unordered_map<uint32_t, std::vector<uint8_t>>& cache);

// ---------------------------------------------------------------- cinematics --
// cinematic.cpp

std::wstring parse_cscn_summary(const std::vector<uint8_t>& blob); ///< CSCN scene overview.

struct CinematicView;
std::wstring cinematic_track_summary(const CinematicView& scene);
bool cinematic_movie_cues(const CinematicView& scene, std::vector<SubtitleLine>& out);
std::vector<std::pair<uint32_t, int>> cinematic_sequence_files(const CinematicView& scene);

/// @brief The scene's inline lines, timed as the movie player shows them (movie_cues()).
bool parse_cscn_subtitles(const std::vector<uint8_t>& blob, std::vector<SubtitleLine>& out);

/// @brief Collect `(fileId, sequenceIndex)` for every asset a CSCN references.
void collect_cscn_filerefs(const std::vector<uint8_t>& blob,
                           std::vector<std::pair<uint32_t, int>>& out);

/// @brief Track counts by group type and totals for curve and flag keys.
std::wstring cscn_track_summary(const std::vector<uint8_t>& blob);

/// @brief Read a CSCN's version, sequence count and text-resource count.
void cscn_counts(const std::vector<uint8_t>& blob, int& version, uint32_t& sequences, uint32_t& textRes);

/// @brief Peek an entry by fileId and report whether it is a Bink movie.
bool peek_is_bink_fileid(Gw2Dat& dat, uint32_t file_id);

/// @brief Fill a STAR packfile's preview (star_field_preview.cpp): the stars
///        from `result.decompressed`, read with their bounds checked, and the
///        atlas the chunk names, decoded from @p dat_path when it is given. A
///        malformed file still becomes PreviewKind::StarField, with its error in
///        `result.star_field.field.error`.
void build_star_field_preview(ExtractedEntry& result, const std::string& dat_path);

/// @brief Fill an `mpsd` map shadow's preview (map_shadow_preview.cpp): its tiles
///        as one picture (PreviewKind::Image), with the map it belongs to in the
///        label when @p file_ids (the entry's own fileIds), or without them
///        @p dat_path and @p base_id, tell which entry this is. A file that is
///        empty, cut off or damaged becomes PreviewKind::Text saying why.
void build_map_shadow_preview(ExtractedEntry& result, const std::string& dat_path, uint32_t base_id,
                              const std::vector<uint32_t>* file_ids = nullptr);

// ------------------------------------------------------------ the dispatcher --
// entry_extractor.cpp

/// @brief Everything CPU-bound about turning raw entry bytes into an ExtractedEntry.
///
/// Independent of how @p raw_bytes was read off disk, which is what makes it
/// safe to run on a background thread.
///
/// @param raw_bytes        On-disk bytes including the CRC32C.
/// @param compression_flag The MFT entry's flag (0 = stored).
/// @param dat_path         Used to resolve model textures and external references.
/// @param already_plain    True when `raw_bytes` is a finished file rather than an
///                         MFT entry, so the CRC32C strip and Method0 inflate are
///                         skipped. Format detection is identical either way.
/// @param base_id          The entry's gw2index base id (mft_index + 1), or 0 if
///                         unknown/not applicable (e.g. a loose file off disk).
///                         When an index DB is open and has a row for this id,
///                         its pre-computed type/container/chunk list is trusted
///                         to route detection (PreviewKind + which chunk-driven
///                         builder to run) instead of re-deriving it from the
///                         magic/chunk sniffers below. The sniffers still run
///                         as the fallback whenever the id is 0, the DB isn't
///                         open, or it has no row for this id.
/// @param file_ids         The entry's own fileIds when the caller has them
///                         (get_by_file_id on its open archive), else null. A
///                         preview that only needs them then does not open the
///                         archive again to look them up.
/// @param stop             ModelLoadOptions::stop, for a model.
/// @param framed           MftData::framed: the bytes carry CRC32C words to check
///                         (ExtractedEntry::damage).
ExtractedEntry decompress_raw_entry(std::vector<uint8_t> raw_bytes, uint16_t compression_flag,
                                    const std::string& dat_path, bool already_plain = false,
                                    uint32_t base_id = 0, const std::vector<uint32_t>* file_ids = nullptr,
                                    const std::function<bool()>& stop = {}, bool framed = true);

} // namespace castlemist::extract
