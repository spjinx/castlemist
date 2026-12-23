/// @file
/// @brief The browser shell's composite data viewer (the character Composite, cmpc),
///        below the Slint surface: the rows it lists, the part preview, the session
///        that reads the file and draws a part on a worker, and the bridge to the
///        classic pane.
/// @ingroup ui
///
/// Three parts, in the order a selection passes through them:
///   - CompositeSession takes the entry's bytes, parses them on its worker
///     (format/composite.h) and publishes a CompositeState on the UI thread. A part's
///     preview (its mesh drawn with its texture, and the texture itself) is read from
///     the archive and drawn on the worker too.
///   - The row builders turn that state into what the lists draw. Pure, tested
///     headless (tests/test_ui_shell_composite.cpp).
///   - composite_doc_entry() says what the classic pane holds; the entry's own bytes
///     stay current there for Structure, Hex, Raw and the raw exports.
///
/// What the file says is read (docs/research/gw2-armor-skins-and-dyes.md). Two
/// readings are inferred, and the viewer labels them UNPROVEN: a blit set's
/// rectIndex as an offset table that groups its rects into slots, and the names
/// of those slots.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/model_types.h"
#include "castlemist/format/composite.h"
#include "castlemist/ui/shell_image.h"

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- labels --

/// "3,879".
std::string composite_count_label(uint64_t n);
/// A packed name ("aconehatih"); "0x…" when the token is not a name.
std::string composite_token_name(uint64_t token);
/// What a FileData type is: "boots", "coat", ... ("" for a type the research
/// note does not name). 0 chest, 1 feet, 2 hands, 3 legs (the bare body), 4 beard,
/// 5 face, 6 hair, 7 ears, 8 boots, 9 coat, 10 gloves, 11 helm, 12 leggings,
/// 13 aquatic helm, 14 shoulders.
std::string composite_slot_name(unsigned type);

// ------------------------------------------------------------- the file --

/// One part of a race (a FileData entry), with its decoded name.
struct CompositePart {
    const castlemist::composite::CompositeFileData* fd = nullptr;
    std::string name;
    int entry = -1;        ///< its place in the race's FileData array
    int same_name = 1;     ///< how many entries of the race carry its token
    bool first = true;     ///< the first of them, the one a lookup by token finds
};

/// The parsed file and what the viewer derives once from it. Built on the worker.
struct CompositeDoc {
    std::shared_ptr<const castlemist::composite::Composite> comp;
    /// Per race (comp->races order), every FileData entry sorted by name, then
    /// token, then file order.
    std::vector<std::vector<CompositePart>> parts;
    /// The race a race's variants refer to (variant_ref_race by name); -1 none.
    std::vector<int> variant_race;
};
/// Builds the doc of @p comp.
std::shared_ptr<const CompositeDoc> make_composite_doc(castlemist::composite::Composite comp);
/// The part of race @p race whose token is @p token (the first entry of that token,
/// as CompositeRace::file_data keeps it); -1 when it has none.
int composite_part_of(const CompositeDoc& doc, int race, uint64_t token);

// -------------------------------------------------------------- overview --

/// "How player characters and humanoid NPCs are put together ... Chunk version 19,
/// config version 15, 291 shared bone scales."
std::string composite_summary(const CompositeDoc& doc);

/// The slot of rect @p rect of @p set when rectIndex reads as an offset table:
/// rects rectIndex[s] .. rectIndex[s + 1] - 1 belong to slot s. -1 when rectIndex
/// is not such a table (not ascending, or not ending at the rect count). UNPROVEN.
int composite_rect_slot(const castlemist::composite::BlitRectSet& set, size_t rect);

struct AtlasRectView {
    float x = 0, y = 0, w = 0, h = 0;   ///< 0..1 of the atlas
    std::string label;                  ///< the rect's place in the file: "7"
    std::string tip;                    ///< "rect 7 · (0, 0) – (384, 256) · slot 6 (UNPROVEN)"
};
struct AtlasView {
    std::string name;                   ///< "ArmorHeavy"
    std::string facts;                  ///< "1024 × 1024 · 18 rects"
    std::vector<AtlasRectView> rects;
};
std::vector<AtlasView> composite_atlases(const castlemist::composite::Composite& comp);

// ----------------------------------------------------------------- races --

struct RaceRow {
    std::string name;     ///< "AsuraMale"
    std::string counts;   ///< "3,879 parts · 322 variants"
};
std::vector<RaceRow> composite_race_rows(const CompositeDoc& doc);

/// One cell of an overview section.
enum class CellKind { Text = 0, File = 1, Part = 2, Muted = 3 };
struct OverviewCell {
    std::string text;
    std::string sub;      ///< the second column of a pair or a fact
    CellKind kind = CellKind::Text;
    uint32_t value = 0;   ///< File: the file id; Part: the part index
    std::string tip;
};
enum class SectionKind { Facts = 1, Chips = 2, Table = 3, Pairs = 4 };
struct OverviewSection {
    SectionKind kind = SectionKind::Facts;
    std::string title;                  ///< "Hair styles"
    std::string count;                  ///< "32"; "" for none
    std::vector<std::string> columns;   ///< Table: the heading of each column
    std::vector<OverviewCell> cells;    ///< Table: row by row
    std::string note;
};
/// A race's overview: its facts, faces, hair styles, ears, beards, bare-body styles,
/// skin patterns, animation overrides and presets. Sections with nothing in them
/// are left out.
std::vector<OverviewSection> composite_race_overview(const CompositeDoc& doc, int race);

// ----------------------------------------------------------------- parts --

/// The parts the list shows, as indices into doc.parts[race]. An empty @p filter
/// keeps all. Digits keep the parts whose mesh id starts with them and those with
/// any file id equal to them; anything else keeps the parts whose name contains it
/// (case ignored).
std::vector<int> composite_part_filter(const CompositeDoc& doc, int race, const std::string& filter);
/// "3,879 parts", "12 of 3,879 parts".
std::string composite_filter_count(size_t shown, size_t all, const char* noun);

// -------------------------------------------------------------- variants --

struct VariantRow {
    int variant = -1;
    std::string name;         ///< the look's packed name
    std::string components;   ///< "7"
    std::string preset;       ///< the body preset: the physique's file name, else its number
    std::string skin;         ///< "style 0 · colour 3"
    std::string names;        ///< the component names, joined
};
/// The variants the list shows. Text keeps the variants whose name or a component's
/// name contains it (case ignored).
std::vector<VariantRow> composite_variant_rows(const CompositeDoc& doc, int race, const std::string& filter);
/// The variant's components: name (a Part cell when the race, or the race its
/// variants refer to, has it), slot and the four colours as stored (brightness,
/// contrast, hue, saturation, lightness), then the eye, hair, pattern and skin
/// colours. As one Table section.
OverviewSection composite_variant_detail(const CompositeDoc& doc, int race, int variant);

// --------------------------------------------------------------- preview --

/// A part drawn for the preview: the mesh lit and framed, wearing its texture where
/// its UVs address it, and the texture alone.
struct PartPreview {
    ImagePixels mesh;           ///< invalid when the mesh did not load
    ImagePixels texture;        ///< invalid when there is none or it did not decode
    std::string mesh_note;      ///< "3 meshes · 1,204 triangles · drawn in rect 7 of ArmorHeavy"
    std::string texture_note;   ///< "texture 151455 · 512 × 256"
    int atlas_rect = -1;        ///< the rect of the part's blit set its texture went into
};
/// Draws @p model (the part's mesh; may be null) with @p texture (may be null): the
/// texture goes where the part's meshes address it. Atlas UVs: into the rect of
/// fd's blit set that holds the most non-skin vertices, at 2x from its top-left
/// (the research note's rule). Whole-square UVs: the texture itself. @p size is the
/// mesh image's side.
PartPreview compose_part_preview(const castlemist::composite::Composite& comp,
                                 const castlemist::composite::CompositeFileData& fd, const ModelPreview* model,
                                 const ModelTextureCPU* texture, int size);

// --------------------------------------------------------------- session --

/// How the session reads the archive. Opened and used on the session's worker only.
struct CompositeSource {
    virtual ~CompositeSource() = default;
    /// The model at @p fileId (no game shaders); null when it is not one.
    virtual std::shared_ptr<ModelPreview> model(uint32_t fileId) = 0;
    /// The texture @p fileId names, decoded to RGBA8; false when it does not.
    virtual bool texture(uint32_t fileId, ModelTextureCPU& out) = 0;
    /// The game shaders of material @p index of the model at @p modelFile, or, with
    /// modelFile 0, of the material file @p materialBase with nothing bound. Textures it
    /// needs that @p textures lacks are decoded and added there. Not ok when there is none.
    virtual GameMaterial game_material(uint32_t /*modelFile*/, uint32_t /*index*/, uint32_t /*materialBase*/,
                                       ModelPreview& /*textures*/) {
        return {};
    }
};
/// The archive at @p datPath, opened on first use.
std::unique_ptr<CompositeSource> composite_dat_source(const std::string& datPath);

/// What the viewer shows. Read on the UI thread; `serial` grows with every change.
struct CompositeState {
    uint64_t serial = 0;
    uint32_t base = 0;
    bool open = false;          ///< an entry is on show
    bool loading = false;       ///< the entry is being parsed
    std::string error;          ///< why it did not parse
    std::shared_ptr<const CompositeDoc> doc;

    // ---- the part preview ----
    uint64_t preview_serial = 0;   ///< grows when the preview changes
    int preview_race = -1, preview_part = -1;
    bool preview_loading = false;
    std::string preview_error;
    std::shared_ptr<const PartPreview> preview;
};

/// @brief Reads what the composite viewer shows, one worker thread behind the UI.
///
/// Every call is made on the UI thread and returns at once; the worker's results
/// arrive through `post` (the UI thread's queue) and `changed` is called after each.
/// A newer open() or close() drops whatever the worker still owes the old entry; a
/// newer preview_part() drops the older preview.
class CompositeSession {
public:
    struct Env {
        std::function<std::unique_ptr<CompositeSource>()> open;   ///< called on the worker
        std::function<void(std::function<void()>)> post;          ///< runs the call on the UI thread
        std::function<void()> changed;                            ///< UI thread: the state changed
        int thumb = 320;                                          ///< the mesh image's side
    };
    explicit CompositeSession(Env env);
    ~CompositeSession();
    CompositeSession(const CompositeSession&) = delete;
    CompositeSession& operator=(const CompositeSession&) = delete;

    const CompositeState& state() const;

    void open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes);
    void close();
    /// Draws part @p part of race @p race (indices into doc.parts).
    void preview_part(int race, int part);

    /// Waits until the worker has nothing left to do (tests).
    void drain();
    /// Whether the worker has nothing in hand and nothing queued.
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/// The session's surroundings for the archive at @p datPath: `open` is filled,
/// `post` and `changed` are the caller's.
CompositeSession::Env composite_session_env(const std::string& datPath);

// ---------------------------------------------------------------- bridge --

/// Whether the classic pane holds the Composite (a cmpc packfile).
bool composite_doc_open();

struct CompositeDocEntry {
    bool open = false;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;  ///< a copy of the decompressed entry
    std::string dat_path;
};
CompositeDocEntry composite_doc_entry();

} // namespace castlemist::ui::shell
