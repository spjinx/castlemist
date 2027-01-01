/// @file
/// @brief The Materials window as the browser shell draws it: a view-model over
///        the classic window's own session (src/ui/detail/material_session.h).
/// @ingroup ui
///
/// The classic Materials window is Dear ImGui in a D3D11 window of its own: it has
/// no controls to read. So the shell's window (src/shell/ui/materials.slint) draws
/// from MaterialsView, a snapshot of exactly what the classic window shows (the
/// material slots, the inspector of the selected one, the browser of every
/// material and texture seen this session), and calls the functions below, each of
/// which does what the classic control of the same name does. The session, the
/// edits and the thumbnails are the classic ones; only the drawing differs.
///
/// materials_controls() lists every control of the classic window with the element
/// that stands for it; tests/test_ui_shell_popups.cpp checks it against
/// material_dialog.cpp's own ImGui calls.
///
/// Every function runs on the UI thread.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

/// A thumbnail of the session. @p id names the pixels: the same id is the same
/// picture until materials_generation() changes. Null while it is not drawn yet.
struct MatImage {
    const void* id = nullptr;
    int width = 0, height = 0;
    const uint8_t* rgba = nullptr;  ///< valid until the next materials call
};

/// One element of the "Mesh Renderer" list.
struct MatSlot {
    uint32_t index = 0;     ///< GameMaterial::index
    std::wstring label;     ///< "name  (shader 123)" or "name  (no game shader)"
    bool ok = false;        ///< it has a usable game shader
    bool selected = false;  ///< the inspector shows it
    bool edited = false;    ///< the accent bar
    bool targeted = false;  ///< the browser assigns to it
    MatImage thumb;
};

/// One texture slot of the selected material.
struct MatTexture {
    int slot = 0;
    std::wstring role;      ///< "Diffuse", "Normal", ...
    std::wstring detail;    ///< "123456   512x512 DXT5", "composited armor atlas   ...", "missing: reads grey"
    int kind = 0;           ///< 0 a texture (thumb), 1 the armor atlas, 2 none
    bool edited = false;
    bool targeted = false;
    MatImage thumb;
};

/// One material constant (a float4 register).
struct MatProperty {
    std::string key;        ///< what the edit functions take
    std::string name;       ///< the uniform's name (show-as-colour is per name)
    std::wstring tip;       ///< "gloover  register 0  (PS)"
    std::array<float, 4> value{};
    bool colour = false;    ///< shown as a colour
    bool edited = false;
};

/// One line of the Shader list.
struct MatShaderChoice {
    int kind = 0;           ///< 0 a caption, 1 Default effect, 2 Blended effect, 3 a shader file (AMAT)
    std::wstring label;
    uint32_t amat = 0;
    bool checked = false;
    bool enabled = true;
};

/// One cell of the browser (a library material, or a texture).
struct MatCell {
    int id = 0;             ///< materials: the library row; textures: the file id
    std::wstring label;
    std::wstring tip;
    bool picked = false;
    MatImage thumb;
};

struct MaterialsView {
    // Toolbar
    std::wstring model;               ///< "model 123456", or empty
    bool offer_shader_mode = false;   ///< "Show in Shader mode" applies
    // Mesh Renderer
    std::wstring slots_note;          ///< what stands in place of the list when it is empty
    std::wstring slots_note2;
    std::vector<MatSlot> slots;
    // Inspector (of the selected slot)
    bool inspector = false;
    uint32_t selected = 0;
    std::wstring title;               ///< "name  (Material)"
    MatImage preview;
    std::wstring shader;              ///< "Shader 123  (blended)"
    uint32_t shader_file = 0;         ///< its file id
    uint32_t model_file = 0;          ///< the model's
    std::vector<MatShaderChoice> shaders;
    std::wstring origin;              ///< "As authored", "Shader changed", "Material #3 of model 9"
    bool no_shader = false;           ///< "No usable game shader: drawn with the reconstruction."
    bool can_revert_shader = false;
    bool can_reset = false;
    std::vector<MatTexture> textures;
    std::vector<MatProperty> properties;
    std::vector<std::wstring> engine_inputs;
    // Browser
    std::wstring banner;              ///< "Select for X - double-click to assign, or drag"; empty when no pick is on
    int tab = 0;                      ///< 0 materials, 1 textures
    int scope = 0;                    ///< materials: 0 all, 1 this model, 2 other models
    float thumb = 76.0f;              ///< thumbnail size
    std::wstring search;
    std::vector<MatCell> cells;
    std::wstring cells_note;          ///< what the grid says while it is empty
    // Status line
    std::wstring status;
    bool status_warning = false;      ///< what the last apply could not do
};

/// The window's state now. At most a few sphere previews are drawn per call, for
/// the slots, the inspector and the cells materials_set_visible named.
MaterialsView materials_view();
/// Changes when the model does: every MatImage id before it is void.
uint64_t materials_generation();
/// The browser cells on show (their previews are drawn; the rest wait).
void materials_set_visible(int first, int count);

// The "Mesh Renderer" list
void materials_select(uint32_t index);       ///< a click on an element
void materials_pick_slot(uint32_t index);    ///< its target button: the browser assigns to it
// The inspector
void materials_shader_pick(int kind, uint32_t amat);  ///< a line of the Shader list (MatShaderChoice)
void materials_use_amat(uint32_t amat);               ///< "Shader file id" and Use
void materials_revert_shader();
void materials_reset_material();
void materials_pick_texture(int slot);       ///< a click on a texture slot: the browser assigns to it
void materials_revert_texture(int slot);
/// A dragged or typed value: live while @p final is false, committed (the thumbnail
/// is drawn again) when it is true.
void materials_set_uniform(const std::string& key, const std::array<float, 4>& value, bool final);
void materials_revert_uniform(const std::string& key);
void materials_show_as(const std::string& name, bool colour);
// The browser
void materials_cancel_pick();                ///< the banner's Cancel, and Escape
void materials_set_tab(int tab);
void materials_set_scope(int scope);
void materials_set_thumb(float size);
void materials_set_search(const std::wstring& text);
void materials_add_model(uint32_t file_id);
void materials_add_texture(uint32_t file_id);
void materials_cell_click(int id);
void materials_cell_activate(int id);        ///< a double-click: assign
/// A drop: library row @p id onto slot @p index, or (tab 1) texture @p id onto
/// texture slot @p slot of the selected material.
void materials_drop(int tab, int id, uint32_t index, int slot);
// The toolbar
void materials_show_shader_mode();
void materials_save();                       ///< Save...: asks for the file
void materials_load();
void materials_reset_all();

/// One control of the classic window (an ImGui call of material_dialog.cpp, by the
/// label it passes) and the element of materials.slint that stands for it.
struct MaterialsControl {
    const char* imgui;     ///< the call's first string: "Add model", "##pick", "CM_MATERIAL"
    const char* classic;   ///< what it is
    const char* element;
};
const std::vector<MaterialsControl>& materials_controls();

} // namespace castlemist::ui::shell
