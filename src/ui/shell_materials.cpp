/// @file
/// @brief The Materials window's view-model for the browser shell
///        (castlemist/ui/shell_materials.h).
///
/// Each part mirrors the function of material_dialog.cpp that draws it (named in
/// the comments), over the same session (detail/material_session.h): what that
/// function shows is what the view holds, and what its controls do is what the
/// functions here do.

#include "castlemist/ui/shell_materials.h"

#include "detail/app_state.h"
#include "detail/material_session.h"
#include "detail/popup_host.h"

#include <commdlg.h>

#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>

namespace castlemist::ui {
namespace {

namespace me = matedit;
using shell::Popup;

/// Where a double-click in the browser goes.
enum class Target { None, Element, TextureSlot };

/// The window's own state: what material_dialog.cpp keeps in its Host.
struct State {
    bool open = false;
    uint32_t selected = 0;   // GameMaterial::index in the inspector
    int tab = 0;             // 0 materials, 1 textures
    int scope = 0;           // materials: 0 all, 1 this model, 2 other models
    float thumb = 76.0f;
    std::wstring search;
    Target target = Target::None;
    uint32_t targetIndex = 0;
    int targetSlot = -1;
    int pickedEntry = -1;
    uint32_t pickedTexture = 0;
    std::wstring status;
    int visFirst = 0, visCount = 48;
    uint64_t generation = 1;
};
State g_mv;

constexpr int kPreviewBudget = 3;  // sphere previews rendered per view

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string upper_first(std::string s) {
    if (!s.empty()) s[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(s[0])));
    return s;
}

bool matches(const std::string& haystack) {
    const std::string q = lower(wide_to_utf8(g_mv.search));
    return q.empty() || lower(haystack).find(q) != std::string::npos;
}

shell::MatImage image(const me::Image& img) {
    shell::MatImage m;
    if (img.empty()) return m;
    m.id = &img;
    m.width = img.width;
    m.height = img.height;
    m.rgba = img.rgba.data();
    return m;
}

void set_status(const std::wstring& s) { g_mv.status = s; }

void pick_target(Target t, uint32_t index, int slot) {
    g_mv.target = t;
    g_mv.targetIndex = index;
    g_mv.targetSlot = slot;
    g_mv.tab = t == Target::TextureSlot ? 1 : 0;
}

std::wstring text(const char* fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    return utf8_to_wide(buf);
}

// draw_slots
void fill_slots(shell::MaterialsView& v, int& budget) {
    ModelPreview* m = me::model();
    if (!m || m->gameMaterials.empty()) {
        if (!m) {
            v.slots_note = L"Select a model in the viewer.";
        } else {
            v.slots_note = L"This model has no game-shader materials.";
            if (!m->materials.empty())  // e.g. a race body the Character Ripper dressed: baked textures only
                v.slots_note2 = L"Its materials are baked by the viewer (a dressed character or race body), "
                                L"not the game's own shaders, so there is nothing here to swap or tune.";
        }
        return;
    }
    for (const GameMaterial& g : m->gameMaterials) {
        shell::MatSlot s;
        s.index = g.index;
        std::string label = me::material_label(g.index);
        label += g.ok ? "  (shader " + std::to_string(g.amatFile) + ")" : "  (no game shader)";
        s.label = utf8_to_wide(label);
        s.ok = g.ok;
        s.selected = g.index == g_mv.selected;
        if (const me::ex::MaterialEdit* e = me::edit_of(g.index); e && !e->empty()) s.edited = true;
        s.targeted = g_mv.target == Target::Element && g_mv.targetIndex == g.index;
        s.thumb = image(me::material_thumbnail(g.index, budget));
        v.slots.push_back(std::move(s));
    }
}

// draw_shader_combo
void fill_shaders(shell::MaterialsView& v, const GameMaterial& g) {
    v.shader = utf8_to_wide("Shader " + std::to_string(g.amatFile) + (g.blendedEffect ? "  (blended)" : ""));
    v.shaders.push_back({0, L"Effect", 0, false, false});
    v.shaders.push_back({1, L"Default effect", 0, !g.blendedEffect, true});
    v.shaders.push_back({2, L"Blended effect", 0, g.blendedEffect, g.hasBlendedEffect});
    v.shaders.push_back({0, L"Shaders seen this session", 0, false, false});
    std::vector<uint32_t> amats;
    for (const auto& l : me::session().library)
        if (l.amat && std::find(amats.begin(), amats.end(), l.amat) == amats.end()) amats.push_back(l.amat);
    std::sort(amats.begin(), amats.end());
    for (uint32_t a : amats) v.shaders.push_back({3, L"Shader " + std::to_wstring(a), a, a == g.amatFile, true});
}

// draw_textures
void fill_textures(shell::MaterialsView& v, const GameMaterial& g, const me::ex::MaterialEdit* e) {
    const ModelPreview& m = *me::model();
    for (const GameSamplerCPU& smp : g.samplers) {
        if (smp.role.empty() && smp.global != 0) continue;  // engine inputs: listed below
        shell::MatTexture t;
        t.slot = smp.slot;
        t.role = utf8_to_wide(upper_first(smp.role));
        const ModelTextureCPU* tex = smp.global == 0 && smp.gameTex >= 0 && smp.gameTex < static_cast<int>(m.textures.size())
                                         ? &m.textures[static_cast<size_t>(smp.gameTex)]
                                         : nullptr;
        if (tex && tex->fileId) {
            t.kind = 0;
            t.thumb = image(me::texture_thumbnail(tex->fileId));
            t.detail = text("%u   %dx%d %s", tex->fileId, tex->width, tex->height, tex->fmt.c_str());
        } else if (tex) {
            t.kind = 1;
            t.detail = text("composited armor atlas   %dx%d", tex->width, tex->height);
        } else {
            t.kind = 2;
            t.detail = L"missing: reads gray";
        }
        t.edited = e && e->textures.count(smp.slot);
        t.targeted = g_mv.target == Target::TextureSlot && g_mv.targetIndex == g.index && g_mv.targetSlot == smp.slot;
        v.textures.push_back(std::move(t));
    }
}

// draw_properties
void fill_properties(shell::MaterialsView& v, const GameMaterial& g, const me::ex::MaterialEdit* e) {
    for (const auto& u : me::ex::material_uniforms(g)) {
        shell::MatProperty p;
        p.key = u.key;
        p.name = u.name;
        p.tip = text("%s  register %d  (%s)%s", u.name.c_str(), u.reg, u.vs && u.ps ? "VS+PS" : u.vs ? "VS" : "PS",
                     u.set ? "" : "   not set by the material: reads 0");
        p.value = u.value;
        p.colour = me::shows_as_colour(u.name);
        p.edited = e && e->uniforms.count(u.key);
        v.properties.push_back(std::move(p));
    }
}

// draw_engine_inputs
void fill_engine_inputs(shell::MaterialsView& v, const GameMaterial& g) {
    static const char* const kNames[] = {"", "Light buffer / other (gray)", "Environment cube (gray)",
                                         "Shadow map (white)", "Scene depth"};
    for (const GameSamplerCPU& smp : g.samplers)
        if (smp.role.empty() && smp.global > 0 && smp.global < 5) v.engine_inputs.push_back(text("Slot %d   %s", smp.slot, kNames[smp.global]));
}

// draw_inspector
void fill_inspector(shell::MaterialsView& v, int& budget) {
    GameMaterial* g = me::game_material(g_mv.selected);
    if (!g) return;
    const me::ex::MaterialEdit* e = me::edit_of(g->index);
    v.inspector = true;
    v.selected = g->index;
    v.shader_file = g->amatFile;
    v.model_file = me::session().model;
    v.title = utf8_to_wide(me::material_label(g->index) + "  (Material)");
    v.preview = image(me::material_thumbnail(g->index, budget));
    fill_shaders(v, *g);
    if (e && e->fromModel) v.origin = text("Material #%u of model %u", e->fromMaterial, e->fromModel);
    else if (e && (e->amatFile || e->blended)) v.origin = L"Shader changed";
    else v.origin = L"As authored";
    v.no_shader = !g->ok;
    v.can_revert_shader = e && e->rebuilds();
    v.can_reset = e && !e->empty();
    fill_textures(v, *g, e);
    fill_properties(v, *g, e);
    fill_engine_inputs(v, *g);
}

// draw_material_grid
void fill_material_cells(shell::MaterialsView& v, int& budget) {
    me::Session& ses = me::session();
    int shown = 0;
    for (size_t i = 0; i < ses.library.size(); ++i) {
        const me::LibraryEntry& l = ses.library[i];
        const bool own = l.model == ses.model;
        if ((g_mv.scope == 1 && !own) || (g_mv.scope == 2 && own)) continue;
        const std::string name = l.name.empty() ? "Material #" + std::to_string(l.index) : l.name;
        if (!matches(name + " " + std::to_string(l.model) + " " + std::to_string(l.amat))) continue;
        shell::MatCell c;
        c.id = static_cast<int>(i);
        c.label = utf8_to_wide(name);
        c.tip = text("%s   model %u, material #%u   shader %u   Double-click: use for the %s slot. Drag: onto any slot.",
                     name.c_str(), l.model, l.index, l.amat, g_mv.target == Target::Element ? "picked" : "selected");
        c.picked = g_mv.pickedEntry == static_cast<int>(i);
        // Cells scrolled out of view cost no preview render.
        const bool visible = shown >= g_mv.visFirst && shown < g_mv.visFirst + g_mv.visCount;
        int none = 0;
        c.thumb = image(me::library_thumbnail(l, visible ? budget : none));
        v.cells.push_back(std::move(c));
        ++shown;
    }
    if (!shown) v.cells_note = ses.library.empty() ? L"Materials of every model you view land here." : L"Nothing matches.";
}

// draw_texture_grid
void fill_texture_cells(shell::MaterialsView& v) {
    me::Session& ses = me::session();
    // This model's textures first, then everything else decoded this session.
    std::vector<uint32_t> ids;
    if (const ModelPreview* m = me::model())
        for (const ModelTextureCPU& t : m->textures)
            if (t.fileId && std::find(ids.begin(), ids.end(), t.fileId) == ids.end()) ids.push_back(t.fileId);
    for (const auto& [id, t] : ses.textures)
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) ids.push_back(id);
    for (uint32_t id : ids) {
        const ModelTextureCPU* t = me::find_texture(id);
        const std::string label = std::to_string(id);
        if (!t || !matches(label + " " + t->fmt)) continue;
        shell::MatCell c;
        c.id = static_cast<int>(id);
        c.label = utf8_to_wide(label);
        c.tip = text("%u   %dx%d %s", id, t->width, t->height, t->fmt.c_str());
        c.picked = g_mv.pickedTexture == id;
        c.thumb = image(me::texture_thumbnail(id));
        v.cells.push_back(std::move(c));
    }
    if (v.cells.empty()) v.cells_note = L"No textures yet.";
}

std::wstring file_dialog(bool save) {
    wchar_t path[MAX_PATH] = L"";
    if (save) wcscpy(path, L"materials.json");
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof ofn;
    ofn.hwndOwner = popup_owner(Popup::Materials, g_app ? g_app->hwnd_main : nullptr);
    ofn.lpstrFilter = L"Material edits (*.json)\0*.json\0All Files\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"json";
    ofn.Flags = OFN_NOCHANGEDIR | (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    const BOOL ok = save ? GetSaveFileNameW(&ofn) : GetOpenFileNameW(&ofn);
    return ok ? path : L"";
}

} // namespace

// ---- what the classic code calls (detail/popup_host.h)

bool open_materials_in_shell() {
    if (!shell::popup_hosted()) return false;
    if (!g_mv.open) {
        g_mv = State{};
        g_mv.open = true;
        ++g_mv.generation;
        if (ModelPreview* m = me::model(); m && !m->gameMaterials.empty()) g_mv.selected = m->gameMaterials.front().index;
        // These are the materials Shader mode draws with: show them.
        // A model without any (a dressed race body) would draw nothing there.
        if (const ModelPreview* m = me::model();
            m && !m->gameMaterials.empty() && g_app->model_mode != castlemist::render::RenderMode::GameShader)
            set_model_mode(castlemist::render::RenderMode::GameShader);
    }
    return present_in_shell(Popup::Materials, nullptr);
}

void close_material_dialog() {
    if (!g_mv.open) return;
    g_mv.open = false;
    popup_gone(Popup::Materials);
}

// material_window_model_changed
void materials_view_model_changed() {
    ++g_mv.generation;  // the thumbnails the view pointed at are gone with the old model
    g_mv.target = Target::None;
    g_mv.pickedEntry = -1;
    ModelPreview* m = g_app ? me::model() : nullptr;
    g_mv.selected = m && !m->gameMaterials.empty() ? m->gameMaterials.front().index : 0;
}

namespace shell {

uint64_t materials_generation() { return g_mv.generation; }

void materials_set_visible(int first, int count) {
    g_mv.visFirst = std::max(0, first);
    g_mv.visCount = std::max(1, count);
}

// draw_ui
MaterialsView materials_view() {
    MaterialsView v;
    if (!g_mv.open || !g_app) return v;
    int budget = kPreviewBudget;
    // draw_toolbar
    if (me::session().model) v.model = L"model " + std::to_wstring(me::session().model);
    const bool shader = g_app->model_mode == castlemist::render::RenderMode::GameShader && !g_app->bgfx_view_active;
    const ModelPreview* m = me::model();
    v.offer_shader_mode = !shader && m && !m->gameMaterials.empty();
    fill_slots(v, budget);
    if (!v.slots.empty()) fill_inspector(v, budget);
    // draw_browser
    if (g_mv.target != Target::None) {
        const std::string what = g_mv.target == Target::Element
                                     ? me::material_label(g_mv.targetIndex)
                                     : "texture slot " + std::to_string(g_mv.targetSlot) + " of " + me::material_label(g_mv.targetIndex);
        v.banner = utf8_to_wide("Select for " + what + " - double-click to assign, or drag");
    }
    v.tab = g_mv.tab;
    v.scope = g_mv.scope;
    v.thumb = g_mv.thumb;
    v.search = g_mv.search;
    if (g_mv.tab == 0) fill_material_cells(v, budget);
    else fill_texture_cells(v);
    const std::wstring& problems = me::session().problems;
    v.status_warning = !problems.empty();
    v.status = !problems.empty() ? problems
               : !g_mv.status.empty() ? g_mv.status
                                      : L"Edits show live in the viewer's Shader mode. The blue bar marks what is edited.";
    return v;
}

void materials_select(uint32_t index) { g_mv.selected = index; }

void materials_pick_slot(uint32_t index) {
    g_mv.selected = index;
    pick_target(Target::Element, index, -1);
}

void materials_shader_pick(int kind, uint32_t amat) {
    const GameMaterial* g = me::game_material(g_mv.selected);
    if (!g) return;
    const me::ex::MaterialEdit* e = me::edit_of(g->index);
    const uint32_t ownAmat = e && e->amatFile ? e->amatFile : 0;
    const uint32_t index = g->index;
    if (kind == 1) me::set_shader(index, ownAmat, false);
    else if (kind == 2 && g->hasBlendedEffect) me::set_shader(index, ownAmat, true);
    else if (kind == 3 && amat) me::set_shader(index, amat, false);
}

void materials_use_amat(uint32_t amat) {
    if (const GameMaterial* g = me::game_material(g_mv.selected); g && amat) me::set_shader(g->index, amat, false);
}

void materials_revert_shader() {
    if (me::game_material(g_mv.selected)) me::revert_shader(g_mv.selected);
}

void materials_reset_material() {
    if (me::game_material(g_mv.selected)) me::reset_material(g_mv.selected);
}

void materials_pick_texture(int slot) {
    if (me::game_material(g_mv.selected)) pick_target(Target::TextureSlot, g_mv.selected, slot);
}

void materials_revert_texture(int slot) {
    if (me::game_material(g_mv.selected)) me::revert_texture(g_mv.selected, slot);
}

void materials_set_uniform(const std::string& key, const std::array<float, 4>& value, bool final) {
    if (!me::game_material(g_mv.selected)) return;
    me::set_uniform_live(g_mv.selected, key, value);
    if (final) me::touch(g_mv.selected);
}

void materials_revert_uniform(const std::string& key) {
    if (me::game_material(g_mv.selected)) me::revert_uniform(g_mv.selected, key);
}

void materials_show_as(const std::string& name, bool colour) {
    me::Session& s = me::session();
    (colour ? s.asVector : s.asColour).erase(name);
    (colour ? s.asColour : s.asVector).insert(name);
}

void materials_cancel_pick() { g_mv.target = Target::None; }
void materials_set_tab(int tab) { g_mv.tab = tab == 1 ? 1 : 0; }
void materials_set_scope(int scope) { g_mv.scope = std::clamp(scope, 0, 2); }
void materials_set_thumb(float size) { g_mv.thumb = std::clamp(size, 48.0f, 140.0f); }
void materials_set_search(const std::wstring& t) { g_mv.search = t; }

void materials_add_model(uint32_t id) {
    const int n = me::add_model_to_library(id);
    set_status(n < 0 ? L"File " + std::to_wstring(id) + L" is not a model with materials."
                     : std::to_wstring(n) + L" materials of model " + std::to_wstring(id) + L" added.");
}

void materials_add_texture(uint32_t id) {
    set_status(me::add_texture(id) ? L"Texture " + std::to_wstring(id) + L" added."
                                   : L"File " + std::to_wstring(id) + L" is not a texture that decodes.");
}

void materials_cell_click(int id) {
    if (g_mv.tab == 0) g_mv.pickedEntry = id;
    else g_mv.pickedTexture = static_cast<uint32_t>(id);
}

void materials_cell_activate(int id) {
    if (g_mv.tab == 0) {
        me::Session& ses = me::session();
        if (id < 0 || id >= static_cast<int>(ses.library.size())) return;
        const me::LibraryEntry l = ses.library[static_cast<size_t>(id)];
        const std::string name = l.name.empty() ? "Material #" + std::to_string(l.index) : l.name;
        const uint32_t to = g_mv.target == Target::Element ? g_mv.targetIndex : g_mv.selected;
        me::assign_material(to, l);
        g_mv.selected = to;
        g_mv.target = Target::None;
        set_status(utf8_to_wide(me::material_label(to)) + L" now draws with " + utf8_to_wide(name) + L".");
        return;
    }
    const uint32_t tex = static_cast<uint32_t>(id);
    if (g_mv.target == Target::TextureSlot) {
        me::set_texture(g_mv.targetIndex, g_mv.targetSlot, tex);
        g_mv.target = Target::None;
        set_status(L"Texture " + std::to_wstring(tex) + L" set.");
    } else {
        set_status(L"Click a texture slot in the inspector first, or drag the texture onto it.");
    }
}

void materials_drop(int tab, int id, uint32_t index, int slot) {
    if (tab == 0) {
        me::Session& ses = me::session();
        if (id >= 0 && id < static_cast<int>(ses.library.size()) && me::game_material(index)) {
            const me::LibraryEntry l = ses.library[static_cast<size_t>(id)];
            me::assign_material(index, l);
        }
        g_mv.selected = index;
    } else if (me::game_material(g_mv.selected) && slot >= 0) {
        me::set_texture(g_mv.selected, slot, static_cast<uint32_t>(id));
    }
}

void materials_show_shader_mode() { set_model_mode(castlemist::render::RenderMode::GameShader); }

void materials_save() {
    const std::wstring p = file_dialog(true);
    if (p.empty() || !g_mv.open) return;
    const std::wstring err = me::save_edits(p);
    set_status(!err.empty() ? err : L"Saved.");
}

void materials_load() {
    const std::wstring p = file_dialog(false);
    if (p.empty() || !g_mv.open) return;
    const std::wstring err = me::load_edits(p);
    set_status(!err.empty() ? err : L"Loaded.");
}

void materials_reset_all() { me::reset_all(); }

const std::vector<MaterialsControl>& materials_controls() {
    static const std::vector<MaterialsControl> kControls = {
        // draw_toolbar
        {"Show in Shader mode", "toolbar button", "mt-shader-mode"},
        {"Save...", "toolbar button", "mt-save"},
        {"Load...", "toolbar button", "mt-load"},
        {"Reset all", "toolbar button", "mt-reset-all"},
        // draw_slots
        {"Mesh Renderer", "section header", "mt-slots-head"},
        {"slot", "a material element (click: inspect)", "mt-slot"},
        {"CM_MATERIAL", "a material dragged from the browser onto an element", "mt-slot-drop"},
        {"##pick", "an element's target button", "mt-slot-pick"},
        // draw_inspector
        {"###inspector", "the selected material's header", "mt-inspector-head"},
        {"##shader", "Shader list", "mt-shader"},
        {"Default effect", "Shader list item", "mt-shader-item"},
        {"Blended effect", "Shader list item", "mt-shader-item"},
        {"##amat", "shader file id box", "mt-amat"},
        {"Use", "uses the shader typed", "mt-amat-use"},
        {"Revert shader", "inspector button", "mt-revert-shader"},
        {"Reset material", "inspector button", "mt-reset-material"},
        // draw_textures
        {"Textures", "section header", "mt-textures-head"},
        {"tex", "a texture slot (click: the browser assigns to it)", "mt-texture"},
        {"CM_TEXTURE", "a texture dragged from the browser onto a slot", "mt-texture-drop"},
        {"Revert", "a texture slot's revert, and a property's (context menu)", "mt-revert"},
        // draw_properties
        {"Properties", "section header", "mt-properties-head"},
        {"props", "the constants table", "mt-properties"},
        {"##v", "a constant: four numbers to scrub, or a color", "mt-value"},
        {"ctx", "a constant's context menu", "mt-value-menu"},
        {"Show as color", "context menu item", "mt-show-colour"},
        {"Show as numbers", "context menu item", "mt-show-numbers"},
        // draw_engine_inputs
        {"Engine inputs", "section header", "mt-engine-head"},
        // draw_browser
        {"target", "the pick banner", "mt-banner"},
        {"Cancel", "the banner's cancel", "mt-banner-cancel"},
        {"browser", "the browser's tabs", "mt-tabs"},
        {"Materials", "tab (and the window's name in its toolbar)", "mt-tab"},
        {"Textures", "tab", "mt-tab"},
        {"##search", "search box", "mt-search"},
        {"##size", "thumbnail size slider", "mt-size"},
        // draw_material_grid
        {"##scope", "All materials / This model / Other models", "mt-scope"},
        {"##model", "model file id box", "mt-model-id"},
        {"Add model", "lists another model's materials", "mt-add-model"},
        {"grid", "the thumbnails", "mt-grid"},
        {"m", "a material cell (click, double-click, drag)", "mt-cell"},
        // draw_texture_grid
        {"##texid", "texture file id box", "mt-texture-id"},
        {"Add texture", "decodes a texture into the browser", "mt-add-texture"},
        {"t", "a texture cell (click, double-click, drag)", "mt-cell"},
        // draw_ui
        {"##materials", "the window", "MaterialsPopup"},
        {"left", "the slots and inspector column", "mt-left"},
        {"right", "the browser column", "mt-right"},
    };
    return kControls;
}

} // namespace shell
} // namespace castlemist::ui
