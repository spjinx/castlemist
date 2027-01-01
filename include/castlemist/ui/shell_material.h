/// @file
/// @brief The browser shell's material viewer (AMAT), below the Slint surface: the
///        session that reads the file on a worker, the rows the card draws, and the
///        bridge to the classic pane.
/// @ingroup ui
///
/// Three parts, in the order a selection passes through them:
///   - MaterialSession takes the entry's bytes, reads them on its worker
///     (castlemist/extract/material_view.h) and publishes a MaterialState on the UI
///     thread. Only the newest open counts.
///   - The row builders turn the file into what the card draws: the facts, the
///     technique tree, the shader list and one shader's tables. Pure, tested headless
///     (tests/test_ui_shell_material.cpp). The disassembly is made by the shell's
///     text viewer on its own worker (extract::shader_disassembly).
///   - material_doc_entry() says what the classic pane holds; the entry's own bytes
///     stay current there for Structure, Hex, Raw and the raw exports.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/db/index_db.h"
#include "castlemist/extract/material_view.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/extract/preview_shape.h"
#include "castlemist/ui/shell_image.h"

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- labels --

/// "BGFX v3 · 4 techniques · 169 programs · 8 samplers". What a shader file holds are its
/// programs: "shader" is the file.
std::string material_summary(const castlemist::extract::AmatView& doc);

/// One line of the facts block: "Sort order" "1".
struct MaterialFact {
    std::string label, value;
};
std::vector<MaterialFact> material_facts(const castlemist::extract::AmatView& doc);

/// A texture slot chip: "0" "diffuse", with the tool's name as its tip when it has one.
struct MaterialSlotChip {
    std::string index, name, tip;
};
std::vector<MaterialSlotChip> material_slot_chips(const castlemist::extract::AmatView& doc);

// ------------------------------------------------------------------- tree --

enum class MaterialTreeKind : int {
    Technique = 0,   ///< "Technique 0", "high · 0x30031E9B"
    Pass = 1,        ///< "Pass 1" (only when a technique has more than one)
    Effect = 2,
};

/// A vertex shader of an effect: "0→#19".
struct MaterialVsChip {
    int variant = 0;
    int shader = 0;
};

struct MaterialTreeRow {
    MaterialTreeKind kind = MaterialTreeKind::Effect;
    std::string title;       ///< technique / pass title, or the effect's name
    std::string sub;         ///< the technique's quality and token; the effect's token
    std::string state;       ///< the effect's render state ("default", "blend one, one")
    std::string flags;       ///< the effect's pass flags spelled out, "" for none
    int pixel = -1;          ///< the effect's pixel shader
    std::vector<MaterialVsChip> vertex;
};
/// Every technique, its passes and their effects, in file order.
std::vector<MaterialTreeRow> material_tree_rows(const castlemist::extract::AmatView& doc);

// ------------------------------------------------------------ shader list --

struct MaterialShaderRow {
    int index = 0;
    std::string label;       ///< "#0"
    std::string stage;       ///< "vertex" / "pixel"
    std::string instructions;///< "75 instr."; "" when not known
    std::string users;       ///< "base/0, add/0, blend/0"; "not used" when no effect names it
    bool unproven = false;   ///< the blob's container is not proven
};
std::vector<MaterialShaderRow> material_shader_rows(const castlemist::extract::AmatView& doc);
/// The effects that use shader @p index: "name/variant" for a vertex shader, the
/// effect's name for a pixel shader, each once, in tree order.
std::string material_shader_users(const castlemist::extract::AmatView& doc, int index);
/// The shaders whose row matches @p filter: the number ("12", "#12"), the stage, or a
/// word of the effects using it. Empty filter: all.
std::vector<int> material_shader_filter(const castlemist::extract::AmatView& doc, const std::string& filter);

// ----------------------------------------------------------- one shader --

/// A row of a shader's tables: a section heading, a row of three columns, or a note.
enum class MaterialInfoKind : int { Heading = 0, Row = 1, Note = 2 };
struct MaterialInfoRow {
    MaterialInfoKind kind = MaterialInfoKind::Row;
    std::string a, b, c;
};
/// "Program #2" title and its facts line ("vertex · vs_5_0 · 48 instructions · bgfx VSH
/// v11 · DXBC · 3,227 bytes").
std::string material_shader_title(const castlemist::extract::AmatView& doc, int index);
std::string material_shader_facts(const castlemist::extract::AmatView& doc, int index);
/// Left: uniforms (name, type, register), the textures it samples, the material
/// constants it takes. Right: inputs, outputs (semantic, register, type), the vertex
/// attributes, and what is not proven about the blob.
std::vector<MaterialInfoRow> material_shader_left(const castlemist::extract::AmatView& doc, int index);
std::vector<MaterialInfoRow> material_shader_right(const castlemist::extract::AmatView& doc, int index);

// ---------------------------------------------------------------- session --

using MaterialModels = std::vector<db::MaterialModel>;

/// What the material is previewed on: the parts of the picked model that use it, or a
/// plain shape.
enum class MaterialShape { Model = 0, Sphere = 1, Box = 2, Flat = 3 };

/// A material ready for the game's own shaders: its shaders, constants and bindings, and
/// the textures they index. Made on the worker, drawn on the UI thread.
struct MaterialShader {
    GameMaterial material;
    ModelPreview textures;
};
/// @p shader can be drawn and means something: it has a colour shader, and every texture
/// the picture cannot do without. @p from_model: a model supplied the textures, and only
/// its diffuse one must be there; without a model the shader must take none at all.
bool material_shader_usable(const MaterialShader& shader, bool from_model);

/// The one picture on show.
struct MaterialPicture {
    ImagePixels pixels;
    bool game_shader = false;  ///< drawn by the material's own shader
    std::string label;         ///< how it was drawn, in a few words; "" with no picture
    std::string note;          ///< why there is no picture; "" with one
};

struct MaterialState {
    uint32_t base = 0;           ///< the entry on show (0: none or a loose file)
    bool loading = false;
    std::string error;           ///< why it did not read
    std::shared_ptr<const castlemist::extract::AmatView> doc;
    uint64_t serial = 0;         ///< document changes, independent of the preview
    std::shared_ptr<const MaterialModels> models;  ///< null if the index cannot answer
    std::string usage;           ///< "Used by 37 materials on 1,204 models"
    std::optional<size_t> materials;   ///< how many different materials use it; not set: the index has none
    int preview_row = -1;
    bool previewing = false;
    ImagePixels preview;
    /// The selected model's diffuse texture alone on each shape: what is shown when the
    /// game shader cannot draw.
    ImagePixels sphere, cube, flat;
    std::string preview_note;
    std::shared_ptr<const MaterialShader> shader;  ///< null: none, or still being read
    bool shading = false;                          ///< the worker is still reading `shader`

    MaterialShape shape = MaterialShape::Model;    ///< the last choice; outlives the entry
    MaterialShape shown = MaterialShape::Model;    ///< what `picture` is of: a material with no model shows a shape
    MaterialPicture picture;
    bool has_models = false;
    bool can_preview = false;                      ///< false: there is only picture.note to show
    int picture_slot = -1;                         ///< the slot of the model on show the pictures wear; -1: not known
};

class MaterialSession {
public:
    struct Env {
        std::function<void(std::function<void()>)> post;             ///< runs the call on the UI thread
        std::function<std::shared_ptr<const nlohmann::json>()> tpl;  ///< the struct template (worker)
        std::function<void()> changed;                               ///< UI thread: the state changed
        // Optional overrides for tests. By default the worker uses the open index
        // and its own archive source. Each loaded model belongs to the session.
        std::function<std::optional<MaterialModels>(uint32_t)> models;
        std::function<std::optional<size_t>(uint32_t)> materials;
        std::function<std::shared_ptr<ModelPreview>(uint32_t)> load;
        /// Worker: the game shaders of material @p index of model file @p model, or with
        /// model 0 of the bare material @p base.
        std::function<std::shared_ptr<MaterialShader>(uint32_t model, uint32_t index, uint32_t base)> shader;
        /// UI thread (it uses the model view's device): draws @p shader on @p shape.
        std::function<bool(const MaterialShader& shader, castlemist::extract::PreviewShape shape, int size,
                           std::vector<uint8_t>& rgba)> draw;
        /// UI thread: the colour (RGB, 0..1) of the box the picture sits in. Empty: dark grey.
        std::function<std::array<float, 3>()> backdrop;
        /// What the notes speak of: a shader file, or one material (its page).
        bool of_material = false;
    };
    explicit MaterialSession(Env env);
    ~MaterialSession();
    MaterialSession(const MaterialSession&) = delete;
    MaterialSession& operator=(const MaterialSession&) = delete;

    const MaterialState& state() const;
    /// @p models: those to show it on, when they are known (a material's own); else every
    /// model the index says uses the shader.
    void open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes, std::string dat_path = {},
              std::shared_ptr<const MaterialModels> models = nullptr);
    /// A row of state().models. A newer pick or entry supersedes any pending result.
    void preview(int row);
    /// Picks the shape, for this material and the ones opened after it.
    void set_shape(MaterialShape shape);
    /// The box has another colour (the theme changed): draws the shader pictures again.
    void backdrop_changed();
    /// Requery model references without replacing the open shader document.
    void refresh_models();
    /// Cancel pending work while waiting to learn whether the next entry is another AMAT.
    void entry_pending();
    void close();
    /// Waits until the worker has nothing left to do (tests).
    void drain();
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

// ----------------------------------------------------------------- bridge --

/// 1 when the classic pane holds an AMAT and a struct template is loaded or found on
/// disk (tpl::available(): no parse on the calling thread).
int material_doc_kind();
struct MaterialDocEntry {
    int kind = 0;
    std::string dat_path;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
};
MaterialDocEntry material_doc_entry();
/// The UI may already have closed an index rejected for the current archive.
std::string material_index_error();

} // namespace castlemist::ui::shell
