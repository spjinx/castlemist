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

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/db/index_db.h"
#include "castlemist/extract/material_view.h"
#include "castlemist/ui/shell_image.h"

struct ModelPreview;

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- labels --

/// "BGFX v3 · 4 techniques · 169 shaders · 8 samplers".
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
/// "Shader #2" title and its facts line ("vertex · vs_5_0 · 48 instructions · bgfx VSH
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

struct MaterialState {
    uint32_t base = 0;           ///< the entry on show (0: none or a loose file)
    bool loading = false;
    std::string error;           ///< why it did not read
    std::shared_ptr<const castlemist::extract::AmatView> doc;
    uint64_t serial = 0;         ///< document changes, independent of the preview
    std::shared_ptr<const MaterialModels> models;  ///< null if the index cannot answer
    std::string usage;
    int preview_row = -1;
    bool previewing = false;
    ImagePixels preview;
    ImagePixels cube;  ///< selected model's diffuse texture on a sample cube
    std::string preview_note;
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
        std::function<std::shared_ptr<ModelPreview>(uint32_t)> load;
    };
    explicit MaterialSession(Env env);
    ~MaterialSession();
    MaterialSession(const MaterialSession&) = delete;
    MaterialSession& operator=(const MaterialSession&) = delete;

    const MaterialState& state() const;
    void open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes, std::string dat_path = {});
    /// A row of state().models. A newer pick or entry supersedes any pending result.
    void preview(int row);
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
