/// @file
/// @brief The shell's Materials window (ui/materials.slint) over the classic
///        window's session (shell_popups.h, castlemist/ui/shell_materials.h): the
///        view copied into the window, and each action sent to the function that
///        does what the classic control does.

#include "shell_popups.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_material_list.h"
#include "shell_popups_util.h"

#include <cstdlib>

namespace castlemist::shell {

using namespace popup_util;
using P = cm::Popup;

namespace {

/// A file id typed into a box; 0 when it is not one.
uint32_t id_of(const slint::SharedString& text) {
    const std::string s(text.data(), text.size());
    char* end = nullptr;
    const unsigned long v = std::strtoul(s.c_str(), &end, 10);
    return end && end != s.c_str() ? static_cast<uint32_t>(v) : 0;
}

/// A few bytes of an image, to tell when the pixels behind the same address changed.
uint32_t sample(const cm::MatImage& img) {
    const size_t n = static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4;
    uint32_t h = 2166136261u ^ static_cast<uint32_t>(img.width * 31 + img.height);
    for (size_t i = 0; i < n; i += 61) h = (h ^ img.rgba[i]) * 16777619u;
    return h;
}

} // namespace

slint::Image Popups::material_image(const cm::MatImage& img, MatPlace place, float points, bool& has) {
    has = img.id && img.rgba && img.width > 0 && img.height > 0;
    ++mat_wanted_;
    if (!has) return {};
    ++mat_ready_;
    const uint32_t mark = sample(img);
    const int side = drawn_side(*materials_, points);
    MatThumb& kept = mat_images_[{img.id, place}];
    if (kept.side != side || kept.mark != mark) {
        const size_t bytes = static_cast<size_t>(img.width) * static_cast<size_t>(img.height) * 4;
        kept = {fitted_image(*materials_, points, points, img.width, img.height, {img.rgba, img.rgba + bytes}), mark, side};
    }
    return kept.image;
}

void Popups::create_materials() {
    materials_ = MaterialsPopup::create();
    const auto& ui = *materials_;
    ui->set_slots(mat_slots_);
    ui->set_shaders(mat_shaders_);
    ui->set_textures(mat_textures_);
    ui->set_properties(mat_properties_);
    ui->set_engine_inputs(mat_engine_);
    ui->set_cells(mat_cells_);
    // What may open a file dialog, or rebuild a shader, runs on the loop's next turn.
    const auto act = [this](std::function<void()> fn) {
        later([this, fn = std::move(fn)] {
            if (!cm::popup_open(P::Materials)) return;
            fn();
            refresh();
        });
    };
    ui->on_tool([act](int which) {
        act([which] {
            switch (which) {
            case 0: cm::materials_show_shader_mode(); break;
            case 1: cm::materials_save(); break;
            case 2: cm::materials_load(); break;
            case 3: cm::materials_reset_all(); break;
            default: break;
            }
        });
    });
    ui->on_slot_clicked([this](int index) {
        cm::materials_select(static_cast<uint32_t>(index));
        refresh();
    });
    ui->on_slot_pick([this](int index) {
        cm::materials_pick_slot(static_cast<uint32_t>(index));
        refresh();
    });
    ui->on_shader_picked([act](int kind, int amat) {
        act([kind, amat] { cm::materials_shader_pick(kind, static_cast<uint32_t>(amat)); });
    });
    ui->on_amat_use([act](slint::SharedString text) {
        if (const uint32_t amat = id_of(text)) act([amat] { cm::materials_use_amat(amat); });
    });
    ui->on_revert_shader([act] { act([] { cm::materials_revert_shader(); }); });
    ui->on_reset_material([act] { act([] { cm::materials_reset_material(); }); });
    ui->on_open_shader([act, this] {
        act([this] {
            if (const uint32_t base = cm::base_of_file_id(cm::materials_view().shader_file)) app_.open_base(base);
        });
    });
    ui->on_open_material([act, this] {
        act([this] {
            const cm::MaterialsView v = cm::materials_view();
            if (const uint32_t base = cm::base_of_file_id(v.model_file); base && app_.material_list)
                app_.material_list->open_slot(base, v.selected);
        });
    });
    ui->on_texture_clicked([this](int slot) {
        cm::materials_pick_texture(slot);
        refresh();
    });
    ui->on_texture_revert([act](int slot) { act([slot] { cm::materials_revert_texture(slot); }); });
    ui->on_value_changed([this](slint::SharedString key, float x, float y, float z, float w, bool done) {
        cm::materials_set_uniform(std::string(key.data(), key.size()), {x, y, z, w}, done);
        refresh();
    });
    ui->on_value_revert([act](slint::SharedString key) {
        act([key = std::string(key.data(), key.size())] { cm::materials_revert_uniform(key); });
    });
    ui->on_value_show_as([this](slint::SharedString name, bool colour) {
        cm::materials_show_as(std::string(name.data(), name.size()), colour);
        refresh();
    });
    ui->on_banner_cancel([this] {
        cm::materials_cancel_pick();
        refresh();
    });
    ui->on_tab_picked([this](int tab) {
        cm::materials_set_tab(tab);
        refresh();
    });
    ui->on_search_edited([this](slint::SharedString text) {
        cm::materials_set_search(wide_of(text));
        refresh();
    });
    ui->on_size_moved([this](int size) {
        cm::materials_set_thumb(static_cast<float>(size));
        refresh();
    });
    ui->on_scope_picked([this](int scope) {
        cm::materials_set_scope(scope);
        refresh();
    });
    ui->on_add_model([act](slint::SharedString text) {
        if (const uint32_t id = id_of(text)) act([id] { cm::materials_add_model(id); });
    });
    ui->on_add_texture([act](slint::SharedString text) {
        if (const uint32_t id = id_of(text)) act([id] { cm::materials_add_texture(id); });
    });
    ui->on_cell_clicked([this](int id) {
        cm::materials_cell_click(id);
        refresh();
    });
    ui->on_cell_activated([act](int id) { act([id] { cm::materials_cell_activate(id); }); });
    ui->on_dropped([act](int tab, int id, int index, int slot) {
        act([tab, id, index, slot] { cm::materials_drop(tab, id, static_cast<uint32_t>(index), slot); });
    });
}

void Popups::refresh_materials() {
    const auto& ui = *materials_;
    cm::materials_set_visible(ui->get_first_visible(), ui->get_visible_count());
    if (const uint64_t g = cm::materials_generation(); g != mat_generation_) {
        mat_generation_ = g;
        mat_images_.clear();  // the model changed: the session's thumbnails are other ones
    }
    const cm::MaterialsView v = cm::materials_view();
    mat_ready_ = mat_wanted_ = 0;
    bool has = false;

    ui->set_model(text_of(v.model));
    ui->set_offer_shader_mode(v.offer_shader_mode);
    ui->set_slots_note(text_of(v.slots_note));
    ui->set_slots_note2(text_of(v.slots_note2));
    std::vector<MtSlot> slots;
    slots.reserve(v.slots.size());
    for (const cm::MatSlot& s : v.slots) {
        MtSlot d{};
        d.index = static_cast<int>(s.index);
        d.label = text_of(s.label);
        d.ok = s.ok;
        d.selected = s.selected;
        d.edited = s.edited;
        d.targeted = s.targeted;
        d.thumb = material_image(s.thumb, MatPlace::Slot, ui->get_slot_side(), has);
        d.has_thumb = has;
        slots.push_back(std::move(d));
    }
    sync(*mat_slots_, slots);

    ui->set_inspector(v.inspector);
    ui->set_inspector_title(text_of(v.title));
    ui->set_preview(material_image(v.preview, MatPlace::Preview, ui->get_preview_side(), has));
    ui->set_has_preview(has);
    if (v.inspector) --mat_wanted_, mat_ready_ -= has ? 1 : 0;  // the same picture as its slot's
    ui->set_shader(text_of(v.shader));
    std::vector<MtShader> shaders;
    for (const cm::MatShaderChoice& s : v.shaders) {
        MtShader d{};
        d.kind = s.kind;
        d.label = text_of(s.label);
        d.amat = static_cast<int>(s.amat);
        d.checked = s.checked;
        d.enabled = s.enabled;
        shaders.push_back(std::move(d));
    }
    sync(*mat_shaders_, shaders);
    ui->set_origin(text_of(v.origin));
    ui->set_no_shader(v.no_shader);
    ui->set_can_revert_shader(v.can_revert_shader);
    ui->set_can_reset(v.can_reset);
    std::vector<MtTexture> textures;
    for (const cm::MatTexture& t : v.textures) {
        MtTexture d{};
        d.slot = t.slot;
        d.role = text_of(t.role);
        d.detail = text_of(t.detail);
        d.kind = t.kind;
        d.edited = t.edited;
        d.targeted = t.targeted;
        if (t.kind == 0) {
            d.thumb = material_image(t.thumb, MatPlace::Texture, ui->get_texture_side(), has);
            d.has_thumb = has;
        }
        textures.push_back(std::move(d));
    }
    sync(*mat_textures_, textures);
    std::vector<MtProperty> properties;
    for (const cm::MatProperty& p : v.properties) {
        MtProperty d{};
        d.key = ss(p.key);
        d.name = ss(p.name);
        d.tip = text_of(p.tip);
        d.x = p.value[0];
        d.y = p.value[1];
        d.z = p.value[2];
        d.w = p.value[3];
        d.colour = p.colour;
        d.edited = p.edited;
        properties.push_back(std::move(d));
    }
    sync(*mat_properties_, properties);
    std::vector<slint::SharedString> engine;
    for (const std::wstring& line : v.engine_inputs) engine.push_back(text_of(line));
    sync(*mat_engine_, engine);

    ui->set_banner(text_of(v.banner));
    ui->set_tab(v.tab);
    ui->set_scope(v.scope);
    ui->set_thumb(static_cast<int>(v.thumb + 0.5f));
    const int first = ui->get_first_visible(), count = ui->get_visible_count();
    std::vector<MtCell> cells;
    cells.reserve(v.cells.size());
    for (size_t i = 0; i < v.cells.size(); ++i) {
        const cm::MatCell& c = v.cells[i];
        MtCell d{};
        d.id = c.id;
        d.label = text_of(c.label);
        d.tip = text_of(c.tip);
        d.picked = c.picked;
        const int wanted = mat_wanted_, ready = mat_ready_;
        d.thumb = material_image(c.thumb, MatPlace::Cell, v.thumb, has);
        d.has_thumb = has;
        // Only the cells on show count as wanted: the rest are drawn when scrolled to.
        if (static_cast<int>(i) < first || static_cast<int>(i) >= first + count) mat_wanted_ = wanted, mat_ready_ = ready;
        cells.push_back(std::move(d));
    }
    sync(*mat_cells_, cells);
    ui->set_cells_note(text_of(v.cells_note));
    ui->set_status(text_of(v.status));
    ui->set_status_warning(v.status_warning);
}

} // namespace castlemist::shell
